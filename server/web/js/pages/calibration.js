// 5. 캘리브레이션 — AOS HV / CV 자동 보정 (목업 5-1 ~ 5-6, API /api/cal/*)
//   #/cal/1 초기화 · /2 수동 범위 결정 · /3 자동 측정 · /4 저장 · /5 검증 · /6 장비 비교
import { get, post, put, del, qs, getToken, live } from '../api.js';
import { canControl } from '../state.js';
import { esc, fmt, fmtTime, fmtDateTime, fmtShort, id2, toast, errMsg, modal, debounce } from '../ui.js';
import { xyChart, onResize, DEV_COLORS } from '../charts.js';

const STEPS = [[1, '초기화'], [2, '수동 범위 결정'], [3, '자동 측정'], [4, '저장'], [5, '검증']];
const TYPES = ['CV_DAC', 'HV_DAC', 'HV_VS'];
const TYPE_LABEL = { HV_DAC: 'HV_DAC', HV_VS: 'HV_ADC (HV_VS)', CV_DAC: 'CV_DAC' };
// HV ADC = MCP3202 12 bit 고정 (2026-11-14 — AD7739 는 더 이상 쓰지 않음)
const ADC_FS = { mcp3202: 4095 };
// HV_ADC 공칭 — 세션의 초기 2 점(vs_init)을 지나는 직선 (없으면 0 → 0 V · FS → 200 V)
function vsNom(s, raw) {
  const v = s.vs_init || { adc_min: 200, adc_max: 2000, v_min: 30, v_max: 170 };
  return v.v_min + (raw - v.adc_min) * (v.v_max - v.v_min) / (v.adc_max - v.adc_min);
}
let viDraft = {};      // HV_ADC 초기화 2 점 — 입력 중인 값 (1 초 폴링이 덮어쓰지 않게)
const JOB_STATE = { running: '진행 중', paused: '일시 정지', wait_user: '확인 필요', wait_point: '측정 대기', wait_next: '결과 확인', done: '완료', aborted: '중단', failed: '실패' };
const JOB_CHIP = { running: 'warn', paused: 'gray', wait_user: 'warn', wait_point: 'warn', wait_next: '', done: 'ok', aborted: 'err', failed: 'err' };
const TARGET_INFO = {
  CV_DAC: { label: 'CV_DAC', tg: 'cv', hw: 'LTC2602 ch0 · −5 ~ +5 V · DMM 10 V 레인지' },
  HV_DAC: { label: 'HV_DAC', tg: 'hv', hw: 'LTC2602 ch1 · 0 ~ 200 V · DMM 1000 V 레인지' },
  HV_VS: { label: 'HV_ADC', tg: 'hv', hw: 'MCP3202 · HV_Vs 표시 · DMM 1000 V 레인지' },
};
const LVL_DOT = { info: 'blue', ok: 'ok', warn: 'warn', error: 'err' };
const PARTIAL_KEY = 'gts_cal_partial';

const nomV = (t, dac) => t === 'CV_DAC' ? (dac + 1) * 10 / 65536 - 5 : (dac + 1) * 200 / 65536;
const sgn = (v, d = 3) => (v === null || v === undefined || Number.isNaN(v)) ? '—' : (v >= 0 ? '+' : '') + Number(v).toFixed(d);
const mmss = (s) => { s = Math.max(0, Math.round(s)); return `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}`; };
const csvUrl = (p) => `${p}${p.includes('?') ? '&' : '?'}token=${encodeURIComponent(getToken())}`;

export async function mount(view, r) {
  let step = stepOf(r);
  let snap = null;                              // GET /api/cal
  let sid = null;                               // 세션 id (바뀌면 측정점 초기화)
  const pts = { sweep: [], verify: [], jog: [] };
  let timer = null, alive = true, busyPoll = false;
  let ui = {};                                  // 단계별 화면 상태 (입력 중인 값 보존)
  const cleanups = [];

  view.innerHTML = `
  <div class="subbar" id="calBar">
    <div id="sesInfo" class="row" style="gap:10px"></div>
    <nav class="cal-steps" id="calSteps" aria-label="캘리브레이션 단계"></nav>
    <div class="row ml-auto" style="gap:10px">
      <div class="pill" id="dmmPill"><span class="dot" id="dmmDot"></span><span id="dmmText">DMM</span><span class="sub" id="dmmSub"></span></div>
      <div class="pill" id="outPill" style="background:var(--panel);border-color:var(--line);color:var(--tx-2)">
        <span class="small mute">출력</span><span class="mono" id="outHv">HV —</span><span class="mono" id="outCv">CV —</span></div>
      <button class="btn estop" type="button" id="estop">비상 정지 · 0 V</button>
    </div>
  </div>
  <div class="page" id="calBody"></div>`;
  const $ = (s) => view.querySelector(s);
  const body = () => $('#calBody');

  $('#estop').addEventListener('click', async () => {
    try { await post('/api/cal/estop'); toast('비상 정지 — HV 0 V · CV 0 V', 'warn'); poll(); }
    catch (e) { toast(errMsg(e), 'err'); }
  });

  // ── 공통 ─────────────────────────────────────────────────────────
  const S = () => snap?.session || null;
  const job = () => S()?.job || null;
  const jobActive = () => ['running', 'paused', 'wait_user', 'wait_point', 'wait_next'].includes(job()?.state);
  const can = () => canControl();

  async function act(btn, fn, okMsg) {
    if (btn) btn.disabled = true;
    try {
      const res = await fn();
      if (okMsg) toast(okMsg, 'ok');
      await poll(true);
      return res;
    } catch (e) {
      toast(errMsg(e), 'err', 6000);
      return undefined;
    } finally {
      if (btn) btn.disabled = false;
    }
  }

  function confirmBox(title, html, okText = '확인', danger = false) {
    return new Promise(res => {
      const m = modal(`<h2>${esc(title)}</h2><p>${html}</p>
        <div class="row" style="justify-content:flex-end;gap:8px">
          <button class="btn" type="button" data-x="0">취소</button>
          <button class="btn ${danger ? 'danger' : 'primary'}" type="button" data-x="1">${esc(okText)}</button></div>`);
      m.el.querySelectorAll('[data-x]').forEach(b => b.addEventListener('click', () => { m.close(); res(b.dataset.x === '1'); }));
      m.el.addEventListener('click', (e) => { if (e.target === m.el) { m.close(); res(false); } });
    });
  }

  function stepDone(n) {
    const s = S();
    if (!s) return false;
    if (n === 1) return !!s.backup_at && (s.mode === 'partial' || s.initialized);
    if (n === 2) return s.counts.points > 0 || jobActive();
    if (n === 3) return s.counts.points > 0 && !(job()?.kind === 'sweep' && jobActive());
    if (n === 4) return Object.keys(s.saved || {}).length > 0;
    if (n === 5) return !!s.verdict;
    return false;
  }

  function renderBar() {
    const s = S();
    $('#calSteps').innerHTML = STEPS.map(([n, t], i) => `
      ${i ? '<span class="sep"></span>' : ''}
      <a href="#/cal/${n}" class="${n === step ? 'on' : stepDone(n) ? 'done' : ''}" ${n === step ? 'aria-current="step"' : ''}>
        <span class="n">${stepDone(n) && n !== step ? '✓' : n}</span>${t}</a>`).join('')
      + `<span class="div"></span><a href="#/cal/6" class="cmp ${step === 6 ? 'on' : ''}"><span class="n">6</span>장비 비교</a>`;
    $('#sesInfo').innerHTML = s
      ? `<span class="label">보정 장비</span>
         <b class="mono">AOS ${id2(s.device_id)}</b><span class="chip warn" style="font-size:11.5px">${esc(s.target_label)}</span><span class="mono small dim">SN ${esc(s.sn || '미입력')}</span>
         <span class="chip ${s.mode === 'partial' ? 'warn' : ''}">${s.mode === 'partial' ? '일부 구간' : '전체'}</span>
         <button class="btn sm" type="button" id="endBtn" ${can() ? '' : 'disabled'}>세션 종료</button>`
      : `<span class="label">캘리브레이션</span><span class="small mute">세션 없음</span>`;
    const eb = $('#endBtn');
    if (eb) eb.onclick = async () => {
      if (!await confirmBox('세션 종료', `HV·CV 를 0 V 로 내리고 콘솔·웹 장비 상세의 제어를 되돌립니다.${
        Object.keys(s.saved || {}).length ? '' : '<br><b style="color:var(--warn-fg)">아직 F/W 에 저장하지 않았습니다.</b>'}`, '종료')) return;
      await act(eb, () => del('/api/cal/session'), '세션 종료');
    };
    const d = snap?.dmm;
    const pill = $('#dmmPill');
    pill.className = 'pill' + (d?.connected ? '' : d?.last_error ? ' bad' : ' warn');
    $('#dmmDot').className = 'dot ' + (d?.connected ? 'ok' : d?.last_error ? 'err' : 'warn');
    $('#dmmText').textContent = d?.idn ? (d.idn.split(',')[1] || 'DMM') : 'DMM';
    $('#dmmSub').textContent = d ? `${d.host}:${d.port}` : '';
    pill.title = d?.last_error || d?.idn || '';
    $('#outHv').textContent = s ? `HV ${fmt(s.out.hv, 1)} V` : 'HV —';
    $('#outCv').textContent = s ? `CV ${fmt(s.out.cv, 3)} V` : 'CV —';
    $('#outPill').style.borderColor = s && (s.out.hv > 0 || s.out.cv !== 0) ? 'var(--warn-line)' : 'var(--line)';
    $('#estop').disabled = !can();
  }

  // ── 폴링 ─────────────────────────────────────────────────────────
  async function poll(force = false) {
    if (!alive || (busyPoll && !force)) return;
    busyPoll = true;
    try {
      snap = await get('/api/cal');
      const s = S();
      if ((s?.id || null) !== sid) {
        sid = s?.id || null;
        pts.sweep = []; pts.verify = []; pts.jog = [];
        ui.built = false;
        if (step !== 6) build();
      }
      if (s) await fetchPoints(s);
      renderBar();
      refresh();
    } catch (e) {
      if (e.status !== 401) console.warn(e);
    } finally {
      busyPoll = false;
    }
  }

  async function fetchPoints(s) {
    const want = { sweep: s.counts.points, verify: s.counts.verify, jog: s.counts.jog };
    for (const k of Object.keys(pts)) {
      if (want[k] < pts[k].length) pts[k] = [];                 // 재측정으로 줄었다
      if (want[k] > pts[k].length) {
        const r2 = await get(`/api/cal/points${qs({ kind: k, since: k === 'jog' ? 0 : pts[k].length })}`);
        pts[k] = k === 'jog' ? r2.rows : pts[k].concat(r2.rows);
      }
    }
  }

  function loop() {
    if (!alive) return;
    poll().finally(() => { if (alive) timer = setTimeout(loop, jobActive() ? 700 : 1500); });
  }

  // ── 단계 화면 ───────────────────────────────────────────────────
  const PAGES = { 1: page1, 2: page2, 3: page3, 4: page4, 5: page5, 6: page6 };
  let cur = null;

  function build() {
    cleanups.splice(0).forEach(f => { try { f(); } catch { /* */ } });
    ui = { built: true };
    if (step !== 1 && step !== 6 && !S()) {
      body().innerHTML = `<div class="panel empty-state">진행 중인 캘리브레이션 세션이 없습니다.<br>
        <a href="#/cal/1">① 초기화</a>에서 장비를 고르고 시작하세요.</div>`;
      cur = null;
      return;
    }
    cur = PAGES[step]();
    cur.build();
    cur.refresh?.();
  }

  function refresh() {
    if (!cur) {
      if (step !== 1 && step !== 6 && S()) build();
      return;
    }
    if (step !== 1 && step !== 6 && !S()) { build(); return; }
    cur.refresh?.();
  }

  // ══════════════════════════════════════════════════════════════════
  // ① 초기화
  // ══════════════════════════════════════════════════════════════════
  function page1() {
    let hasSes = null;
    const pending = (() => { try { return JSON.parse(sessionStorage.getItem(PARTIAL_KEY) || 'null'); } catch { return null; } })();

    function buildStart() {
      const pairs = live.last?.overview?.pairs || [];
      const online = (i) => pairs.find(p => p.id === i)?.aos?.online;
      body().innerHTML = `
      <div class="cal2c">
        <section class="panel col" style="gap:14px">
          <div class="row"><h2>새 캘리브레이션</h2><span class="small mute">DMM 은 하나 — 한 번에 한 장비</span></div>
          ${pending ? `<div class="banner warn txt">일부 구간 재보정 — ${TARGET_INFO[pending.target || 'HV_DAC'].label} ${pending.from} ~ ${pending.to} V (간격 ${pending.step} V) 로 이어서 합니다. 시작을 누르세요.</div>` : ''}
          <div><span class="fl">보정 대상 — 한 번에 하나</span>
            <div class="f3" id="cTgt">${TYPES.map((t, i) => `<button type="button" class="tcard ${i === 0 ? 'on' : ''}" data-v="${t}">
              <span class="nm">${TARGET_INFO[t].label}</span><span class="small mute">${TARGET_INFO[t].hw}</span></button>`).join('')}</div></div>
          <div class="f2">
            <div><label class="fl" for="cDev">보정 장비</label>
              <select id="cDev">${Array.from({ length: 20 }, (_, i) => i + 1).map(i =>
                `<option value="${i}">AOS ${id2(i)} ${online(i) ? '· 온라인' : ''}</option>`).join('')}</select></div>
            <div><label class="fl" for="cSn">SN (장비 일련번호)</label><input type="text" id="cSn" placeholder="예: H753-0231" style="width:100%"></div>
            <div><span class="fl">보정 방식</span>
              <div class="seg" id="cMode"><button type="button" data-v="full" class="on">전체 보정</button><button type="button" data-v="partial">일부 구간</button></div></div>
          </div>
          <div class="small mute" id="cModeHelp"></div>
          <div class="row"><button class="btn primary lg grow" type="button" id="cStart" ${can() ? '' : 'disabled'}>캘리브레이션 시작</button></div>
          <div class="small mute">시작하면 이 장비는 콘솔·웹 장비 상세에서 조작할 수 없고, 측정 run 도 시작되지 않습니다. 세션을 종료하면 풀립니다.</div>
        </section>
        <section class="panel col" style="gap:12px">
          <div class="row"><h2>Keysight DMM</h2><span class="chip gray">LAN · SCPI</span></div>
          <div class="f2" style="grid-template-columns:2fr 1fr">
            <div><label class="fl" for="dHost">IP</label><input type="text" id="dHost" style="width:100%"></div>
            <div><label class="fl" for="dPort">포트</label><input type="number" id="dPort"></div>
          </div>
          <div class="f2">
            <div class="chk"><span class="m">V</span><span>HV 레인지</span><span class="v">1000 V 고정</span></div>
            <div class="chk"><span class="m">V</span><span>CV 레인지</span><span class="v">10 V 고정</span></div>
          </div>
          <div class="daclist" id="dIdn">*IDN? → —</div>
          <button class="btn" type="button" id="dConn" ${can() ? '' : 'disabled'}>연결 · *IDN?</button>
          <div class="row" style="margin-top:6px"><h2>최근 보정</h2><span class="small mute" id="hDev"></span></div>
          <div class="col" id="hRecent" style="gap:6px"></div>
        </section>
      </div>`;
      let mode = pending ? 'partial' : 'full';
      let target = pending?.target || 'CV_DAC';
      const setTgt = (v) => { target = v; $('#cTgt').querySelectorAll('.tcard').forEach(b => b.classList.toggle('on', b.dataset.v === v)); };
      $('#cTgt').querySelectorAll('.tcard').forEach(b => b.addEventListener('click', () => setTgt(b.dataset.v)));
      setTgt(target);
      const setMode = (v) => {
        mode = v;
        $('#cMode').querySelectorAll('button').forEach(b => b.classList.toggle('on', b.dataset.v === v));
        $('#cModeHelp').textContent = v === 'full'
          ? '백업 → EEPROM 선형 초기화 → 수동 범위 → 자동 측정 → 저장 → 검증'
          : '초기화 없이 지정 구간만 다시 재서 기존 테이블에 합칩니다 (구간 안 교체, 밖 유지)';
      };
      $('#cMode').querySelectorAll('button').forEach(b => b.addEventListener('click', () => setMode(b.dataset.v)));
      setMode(mode);
      if (pending) { $('#cDev').value = pending.device_id; $('#cSn').value = pending.sn || ''; }
      else { const on = pairs.find(p => p.aos?.online); if (on) $('#cDev').value = on.id; }
      const d = snap?.dmm;
      $('#dHost').value = d?.host || '192.168.0.12';
      $('#dPort').value = d?.port || 5025;
      $('#dIdn').textContent = `*IDN? → ${d?.idn || '—'}`;
      const loadRecent = async () => {
        const dev = +$('#cDev').value;
        $('#hDev').textContent = `AOS ${id2(dev)}`;
        try {
          const h = await get(`/api/cal/history${qs({ device_id: dev, limit: 5 })}`);
          $('#hRecent').innerHTML = h.rows.length ? h.rows.map(r => `
            <div class="chk ${r.verdict === 'pass' ? 'ok' : r.verdict === 'fail' ? 'bad' : ''}">
              <span class="m">${r.verdict === 'pass' ? '✓' : r.verdict === 'fail' ? '!' : '·'}</span>
              <span><span class="mono">${fmtShort((r.created || 0) * 1000)}</span> <b class="mono small">${esc(TARGET_INFO[r.target]?.label || '')}</b> <span class="mute small">SN ${esc(r.sn || '—')} · ${r.mode === 'partial' ? '일부' : '전체'}</span></span>
              <span class="v">${(r.saved_types || []).join(' · ') || '저장 안 함'}</span></div>`).join('')
            : '<div class="small mute">기록 없음</div>';
          if (!$('#cSn').value && h.rows[0]?.sn) $('#cSn').value = h.rows[0].sn;
        } catch { $('#hRecent').innerHTML = ''; }
      };
      $('#cDev').addEventListener('change', loadRecent);
      loadRecent();
      $('#dConn').addEventListener('click', (e) => act(e.currentTarget, async () => {
        const res = await post('/api/cal/dmm/connect', { host: $('#dHost').value.trim(), port: +$('#dPort').value });
        $('#dIdn').textContent = `*IDN? → ${res.idn}`;
      }, 'DMM 연결됨'));
      $('#cStart').addEventListener('click', (e) => act(e.currentTarget, async () => {
        await post('/api/cal/session', { device_id: +$('#cDev').value, target, sn: $('#cSn').value.trim(),
          mode });
        if (pending && mode === 'partial') {
          const tg = TARGET_INFO[target].tg;
          await put('/api/cal/plan', { [tg]: { enabled: true, include_zero: false, start: +pending.from, end: +pending.to, step: +pending.step } });
          sessionStorage.removeItem(PARTIAL_KEY);
        }
      }, '캘리브레이션 세션 시작'));
    }

    function buildSes() {
      const s = S();
      body().innerHTML = `
      <div class="calL">
        <section class="panel col" style="gap:12px">
          <h2>연결</h2>
          <div class="chk" id="dRow"><span class="m" id="dMark">·</span>
            <span>DMM <span class="mono small dim" id="dAddr"></span></span>
            <button class="btn sm" type="button" id="dRe" ${can() ? '' : 'disabled'}>재연결</button></div>
          <div class="daclist" id="dIdn2"></div>
          <div class="chk"><span class="m">↔</span><span>AOS 경로</span><span class="v">UDP 5500 → 브리지 → UART2</span></div>
          <div class="t2" id="sesKv"></div>
          <div class="banner info txt" style="font-size:11.5px">HV 상한 ${snap.limits.hv_max} V · CV ${snap.limits.cv_min}~+${snap.limits.cv_max} V ·
            램프 ${snap.limits.ramp_step_v} V/step · 테이블 최대 ${snap.limits.no_max} point</div>
        </section>
        <section class="panel col" style="gap:10px">
          <div class="row"><h2>사전 점검</h2><span class="small mute">자동 점검 + 사용자 확인</span>
            <span class="ml-auto chip" id="pcAuto">자동 —</span><span class="chip" id="pcUser">확인 —</span>
            <button class="btn sm" type="button" id="pcRun" ${can() ? '' : 'disabled'}>점검 실행</button></div>
          <div class="col" id="pcList" style="gap:7px"></div>
          <div class="label" style="margin-top:6px">사용자 확인</div>
          <div class="col" id="ucList" style="gap:7px">
            ${(s.tg === 'cv'
              ? [['wiring', 'CV 출력 단자 ↔ DMM 입력 배선 (HI / LO 극성)'], ['cv', 'DMM 10 V 레인지로 측정 (서버가 설정)'],
                ['load', '부하 조건 확인 · HV 출력 0 V']]
              : [['wiring', 'HV 출력 단자 ↔ DMM 입력 배선 (HI / LO 극성)'], ['cv', 'DMM 1000 V 레인지로 측정 (서버가 설정)'],
                ['load', '부하 조건 · 고압 경고 표시 · 커버 닫힘']]).map(([k, t]) =>
              `<label class="chk" style="cursor:pointer"><input type="checkbox" data-uc="${k}"><span>${t}</span><span class="v"></span></label>`).join('')}
          </div>
        </section>
        <section class="panel col" style="gap:10px">
          <div class="row"><h2>F/W 보정 테이블</h2>
            <button class="btn sm ml-auto" type="button" id="bkBtn" ${can() ? '' : 'disabled'}>읽기 · 백업</button></div>
          <div class="col" id="tblList" style="gap:8px"></div>
          <div class="small mute">스파크라인: 공칭 대비 편차 — <span style="color:#6FA8DC">백업</span> · <span style="color:#E39A3B">지금 F/W</span></div>
          <div id="initBox"></div>
          <a class="btn primary lg" href="#/cal/2" id="next1">다음 — 수동 범위 결정 →</a>
          <div class="small mute" id="next1Help" style="text-align:center"></div>
        </section>
      </div>`;
      $('#dRe').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/dmm/connect', {}), 'DMM 연결됨'));
      $('#pcRun').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/precheck', { user_checks: userChecks() })));
      view.querySelectorAll('[data-uc]').forEach(c => c.addEventListener('change', () => {
        post('/api/cal/precheck', { user_checks: userChecks() }).then(() => poll(true)).catch(e => toast(errMsg(e), 'err'));
      }));
      $('#bkBtn').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/backup'), 'F/W 테이블 백업 완료'));
      const uc = s.user_checks || {};
      view.querySelectorAll('[data-uc]').forEach(c => { c.checked = !!uc[c.dataset.uc]; });
    }

    function userChecks() {
      const o = {};
      view.querySelectorAll('[data-uc]').forEach(c => { o[c.dataset.uc] = c.checked; });
      return o;
    }

    function refreshSes() {
      const s = S();
      $('#dIdn2').textContent = snap.dmm.last_error && !snap.dmm.connected ? snap.dmm.last_error : `*IDN? → ${snap.dmm.idn || '—'}`;
      $('#dRow').className = 'chk ' + (snap.dmm.connected ? 'ok' : 'bad');
      $('#dMark').textContent = snap.dmm.connected ? '✓' : '!';
      $('#dAddr').textContent = `${snap.dmm.host}:${snap.dmm.port}`;
      $('#sesKv').innerHTML = [['장비', `AOS ${id2(s.device_id)}`], ['SN', s.sn || '미입력'], ['시작', fmtShort(s.created * 1000)]]
        .map(([k, v]) => `<div><div class="k">${k}</div><div class="v" style="font-size:13px">${esc(v)}</div></div>`).join('');
      const ch = s.checks || [];
      $('#pcList').innerHTML = ch.length ? ch.map(c => `
        <div class="chk ${c.ok ? 'ok' : 'bad'}"><span class="m">${c.ok ? '✓' : '!'}</span>
          <span><b style="font-weight:600">${esc(c.label)}</b> <span class="how">${esc(c.how || '')}</span></span>
          <span class="v">${esc(c.value ?? '')}</span></div>`).join('')
        : '<div class="small mute">아직 점검하지 않았습니다 — [점검 실행]</div>';
      const okN = ch.filter(c => c.ok).length;
      $('#pcAuto').textContent = `자동 ${okN} / ${ch.length || 6}`;
      $('#pcAuto').className = 'ml-auto chip ' + (ch.length && okN === ch.length ? 'ok' : 'warn');
      const uc = userChecks();
      const ucN = Object.values(uc).filter(Boolean).length;
      $('#pcUser').textContent = `확인 ${ucN} / 3`;
      $('#pcUser').className = 'chip ' + (ucN === 3 ? 'ok' : 'warn');
      view.querySelectorAll('[data-uc]').forEach(c => c.parentElement.classList.toggle('ok', c.checked));
      // 테이블
      const bk = s.backup || {}, fw = s.fw || {};
      $('#tblList').innerHTML = s.backup_at ? TYPES.filter(t => fw[t] || bk[t]).map(t => {
        const b = bk[t], f = fw[t];
        return `<div class="chk ok" style="grid-template-columns:96px minmax(0,1fr) auto">
          <span><span class="mono" style="color:var(--warn-fg);font-weight:600">${t}</span><br><span class="small mute">백업 ${b?.no ?? '—'} p</span></span>
          <canvas class="calcv" height="40" data-spark="${t}"></canvas>
          <span class="v">지금 F/W ${f?.no ?? '—'} p<br>${f ? `${fmt(f.x[0], t === 'HV_VS' ? 0 : 2)} ~ ${fmt(f.x[f.x.length - 1], t === 'HV_VS' ? 0 : 2)}` : ''}</span></div>`;
      }).join('') + `<div class="small mute">백업 ${fmtDateTime(s.backup_at)}</div>`
        : '<div class="small mute">아직 읽지 않았습니다 — 초기화·일부 구간 보정 모두 백업이 먼저입니다</div>';
      view.querySelectorAll('[data-spark]').forEach(cv => {
        const t = cv.dataset.spark, b = bk[t], f = fw[t];
        const dev = (tb) => tb ? tb.x.map((x, i) => t === 'HV_VS'
          ? [x, tb.y[i] - vsNom(s, x)] : [tb.y[i], x - nomV(t, tb.y[i])]).filter(p => !(p[0] === 0)) : [];
        xyChart(cv, { height: 40, bare: true, ref: 'zero', series: [{ points: dev(b), color: '#6FA8DC', width: 1.5 }, { points: dev(f), color: '#E39A3B', width: 1.2, dash: [3, 3] }],
          emptyText: '' });
      });
      // 초기화 박스
      const ib = $('#initBox');
      if (ib.contains(document.activeElement) && document.activeElement.tagName === 'INPUT') {
        /* HV_ADC 2 점 입력 중 — 다시 그리지 않는다 */
      } else if (s.mode === 'partial') {
        ib.innerHTML = `<div class="banner info txt">일부 구간 보정 — 기존 테이블을 그대로 쓰므로 선형 초기화를 하지 않습니다.</div>`;
      } else {
        ib.innerHTML = `<div class="col" style="gap:9px;padding:12px 13px;border-radius:9px;background:#221C12;border:1px solid var(--warn-line)">
          <div class="row"><b style="color:var(--warn-fg)">EEPROM 선형 초기화</b><span class="small dim">이전 보정값의 영향을 없앰</span>
            <span class="ml-auto chip ${s.initialized ? 'ok' : 'warn'}">${s.initialized ? '완료' : '필수'}</span></div>
          ${s.target === 'HV_VS' ? (() => {
            const v = { ...(s.vs_init || {}), ...viDraft };
            return `<div class="daclist">HV_ADC 2 점 — 예상 ADC 최소·최대와 그때의 전압 (0 ~ 4095)</div>
            <div class="f2">
              <div><label class="fl" for="viA0">예상 ADC 최소</label><input type="number" id="viA0" min="0" max="4095" step="1" value="${v.adc_min ?? 200}"></div>
              <div><label class="fl" for="viV0">그때 전압 (V)</label><input type="number" id="viV0" step="0.1" value="${v.v_min ?? 0}"></div>
              <div><label class="fl" for="viA1">예상 ADC 최대</label><input type="number" id="viA1" min="0" max="4095" step="1" value="${v.adc_max ?? 2000}"></div>
              <div><label class="fl" for="viV1">그때 전압 (V)</label><input type="number" id="viV1" step="0.1" value="${v.v_max ?? 200}"></div>
            </div><span class="small mute">입력값은 저장되어 다음 장비에도 기본으로 씁니다 · HV_ADC 만 초기화 — HV_DAC 테이블은 그대로 (출력용으로 읽기만)</span>`;
          })() : `<div class="daclist">${{ HV_DAC: 'HV_DAC  0 V → 0 · 200 V → 60000', CV_DAC: 'CV_DAC  −5 V → 0 · +5 V → 65535' }[s.target]}<br><span class="mute">${esc(s.target_label)} 만 초기화 — 다른 테이블은 그대로</span></div>`}
          <div class="row"><button class="btn grow" type="button" id="rsBtn" ${can() && s.backup_at ? '' : 'disabled'}>백업으로 복원</button>
            <button class="btn primary grow" type="button" id="inBtn" ${can() && s.backup_at ? '' : 'disabled'}>${s.initialized ? '다시 초기화' : '선형 초기화'}</button></div></div>`;
        $('#inBtn').onclick = async (e) => {
          const b = e.currentTarget;
          let body = {};
          if (s.target === 'HV_VS') {
            const n = (id) => { const x = parseFloat($('#' + id).value); return Number.isFinite(x) ? x : null; };
            body = { adc_min: n('viA0'), adc_max: n('viA1'), v_min: n('viV0'), v_max: n('viV1') };
            if (Object.values(body).some(x => x === null) || body.adc_max <= body.adc_min || body.v_max <= body.v_min) {
              toast('예상 ADC 최소 < 최대, 전압 최소 < 최대 로 입력하세요', 'err'); return;
            }
          }
          const pts = s.target === 'HV_VS' ? ` (ADC ${body.adc_min} → ${body.v_min} V · ${body.adc_max} → ${body.v_max} V)` : '';
          if (!await confirmBox('EEPROM 선형 초기화', `${esc(s.target_label)} 테이블을 2 점 선형${esc(pts)}으로 덮어씁니다. 백업은 서버에 있습니다.`, '초기화')) return;
          const ok = await act(b, () => post('/api/cal/init', body), '선형 초기화 완료 — F/W 되읽기 일치');
          if (ok) viDraft = {};
        };
        ['viA0', 'viA1', 'viV0', 'viV1'].forEach(id => {
          const el = $('#' + id); if (!el) return;
          const key = { viA0: 'adc_min', viA1: 'adc_max', viV0: 'v_min', viV1: 'v_max' }[id];
          el.addEventListener('input', () => { const x = parseFloat(el.value); if (Number.isFinite(x)) viDraft[key] = x; });
          // 칸을 벗어나면 저장 — 이 세션 + 다음 장비 기본값 (F/W 에는 '선형 초기화' 때 씀)
          el.addEventListener('change', async () => {
            if (!can() || !Object.keys(viDraft).length) return;
            try { await put('/api/cal/vs-init', viDraft); viDraft = {}; toast('HV_ADC 초기 2 점 저장 — 다음 장비도 이 값으로 시작', 'ok'); poll(true); }
            catch (e) { toast(errMsg(e), 'err', 6000); }
          });
        });
        $('#rsBtn').onclick = async (e) => {
          const b = e.currentTarget;
          if (!await confirmBox('백업으로 복원', `세션 시작 때 읽은 ${esc(s.target_label)} 테이블을 F/W 에 다시 씁니다.`, '복원', true)) return;
          act(b, () => post('/api/cal/restore'), '백업 테이블로 복원');
        };
      }
      const allAuto = ch.length && okN === ch.length;
      const ready = allAuto && ucN === 3 && s.backup_at && (s.mode === 'partial' || s.initialized);
      $('#next1').classList.toggle('primary', !!ready);
      $('#next1Help').textContent = ready ? '' : [!allAuto && '자동 점검', ucN < 3 && '사용자 확인', !s.backup_at && '백업',
        s.mode === 'full' && !s.initialized && '선형 초기화'].filter(Boolean).join(' · ') + ' 이(가) 남아 있습니다';
    }

    return {
      build() { hasSes = !!S(); hasSes ? buildSes() : buildStart(); },
      refresh() {
        if (!!S() !== hasSes) { this.build(); }
        if (S()) refreshSes();
      },
    };
  }

  // ══════════════════════════════════════════════════════════════════
  // ② 수동 범위 결정
  // ══════════════════════════════════════════════════════════════════
  function page2() {
    let tg = S().tg, last = null, dirty = false;
    const DELTA = { hv: [-10, -1, -0.1, 0.1, 1, 10], cv: [-1, -0.1, -0.01, 0.01, 0.1, 1] };
    return {
      build() {
        body().innerHTML = `
        <div class="cal3">
          <section class="panel col" style="gap:12px">
            <div class="row"><h2>출력 조그</h2>
              <span class="chip warn ml-auto">${tg === 'hv' ? 'HV · LTC2602 ch1' : 'CV · LTC2602 ch0'}</span></div>
            <div class="inset" style="padding:14px">
              <div class="row"><span class="small mute">설정 전압</span><span class="small mute ml-auto">DAC (F/W 테이블로 계산)</span></div>
              <div class="row" style="align-items:baseline;margin-top:6px"><span class="bigv" id="jV">—</span>
                <span class="mono ml-auto" style="font-size:20px;font-weight:600" id="jD">—</span></div>
            </div>
            <div class="jog" id="jBtns"></div>
            <div class="f3" style="grid-template-columns:1fr 1fr auto;align-items:end">
              <div><label class="fl" for="jIn">전압 (V)</label><input type="number" id="jIn" step="0.1"></div>
              <div><label class="fl" for="jDac">또는 DAC</label><input type="number" id="jDac" min="0" max="65535" step="1"></div>
              <button class="btn" type="button" id="jGo">이동</button>
            </div>
            <div class="small mute" id="jHelp"></div>
            <div class="t3" id="jLive"></div>
            <div class="f2">
              <button class="btn" type="button" id="jMin" style="color:var(--warn-fg);border-color:var(--warn-line);background:var(--warn-bg)">이 값을 최소로</button>
              <button class="btn" type="button" id="jMax" style="color:var(--warn-fg);border-color:var(--warn-line);background:var(--warn-bg)">이 값을 최대로</button>
              <button class="btn" type="button" id="jRead">다시 읽기</button>
              <button class="btn" type="button" id="jZero">0 V 로 복귀</button>
            </div>
          </section>
          <section class="panel col" style="gap:8px;min-width:0">
            <div class="row"><h2 id="jcTitle">조그 기록 — 설정 대비 DMM 실측</h2><span class="small mute">점선은 1 : 1</span></div>
            <canvas class="calcv" id="jChart" style="height:340px"></canvas>
            <div class="tbl-wrap"><table class="t fixed"><thead><tr><th>시각</th><th>대상</th><th class="n">설정 (V)</th><th class="n">DAC</th>
              <th class="n">DMM (V)</th><th class="n">편차 (V)</th><th class="n">HV_Vs</th><th class="n">ADC raw</th></tr></thead><tbody id="jRows"></tbody></table></div>
          </section>
          <section class="panel col" style="gap:12px">
            <div class="row"><h2>범위 결정</h2><span class="small mute">자동 측정에 쓸 스윕</span><span class="chip ml-auto" id="pSaved">저장됨</span></div>
            ${['hv', 'cv'].map(t => `
            <div class="inset col" style="padding:13px;gap:9px;${t === tg ? '' : 'display:none'}">
              <div class="row"><input type="checkbox" id="${t}En" disabled><label for="${t}En" style="font-weight:600;cursor:pointer">${t === 'hv' ? 'HV 스윕 <span class="small mute" style="font-weight:400">— HV_DAC · HV_ADC 동시</span>' : 'CV 스윕 <span class="small mute" style="font-weight:400">— CV_DAC</span>'}</label>
                <span class="ml-auto mono" style="font-weight:600;color:var(--warn-fg)" id="${t}Cnt">—</span></div>
              ${t === 'hv' ? '<label class="row small" style="gap:8px;cursor:pointer"><input type="checkbox" id="hvZero"> 0 V 기준점 포함 (DAC 0)</label>' : ''}
              <div class="f3">
                <div><label class="fl" for="${t}Start">시작 (V)</label><input type="number" id="${t}Start" step="${t === 'hv' ? 1 : 0.1}"></div>
                <div><label class="fl" for="${t}End">끝 (V)</label><input type="number" id="${t}End" step="${t === 'hv' ? 1 : 0.1}"></div>
                <div><label class="fl" for="${t}Step">간격 (V)</label><input type="number" id="${t}Step" step="${t === 'hv' ? 0.5 : 0.01}" min="0"></div>
              </div>
              <div class="small" id="${t}Mark"></div>
              <div class="meter" id="${t}Meter"><i></i></div>
              <div class="daclist" id="${t}List"></div>
              <div class="small" id="${t}Err" style="color:var(--err-fg)"></div>
            </div>`).join('')}
            <div class="f2">
              <div><label class="fl" for="pFirst">초기 안정화 (ms) · 첫 점</label><input type="number" id="pFirst" step="500" min="2000" max="60000"></div>
              <div><label class="fl" for="pSettle">안정화 (ms) · 각 점</label><input type="number" id="pSettle" step="50" min="0"></div>
            </div>
            <div class="f2">
              <div><label class="fl" for="pAvg">DMM 평균 (회)</label><input type="number" id="pAvg" min="1" max="100"></div>
              <div><label class="fl" for="pSense">HV_Vs 평균 (ms)</label><input type="number" id="pSense" step="50" min="50"></div>
            </div>
            <div class="small mute">초기 안정화는 작업 시작 · DMM 옮긴 뒤 · 일시 정지 재개 뒤 첫 점에만 (최소 2000 ms)</div>
            <div class="f2"><button class="btn primary lg" type="button" id="goSweep">자동 측정 →</button>
              <button class="btn lg" type="button" id="goStep" style="color:var(--warn-fg);border-color:var(--warn-line);background:var(--warn-bg)">한 점씩 측정 →</button></div>
            <div class="small mute" id="goHelp" style="text-align:center"></div>
          </section>
        </div>`;
        const jog = (body_) => act(null, async () => { last = await post('/api/cal/jog', { target: tg, ...body_ }); renderJog(); });
        $('#jGo').addEventListener('click', () => {
          const d = $('#jDac').value, v = $('#jIn').value;
          if (d !== '') jog({ dac: +d }); else if (v !== '') jog({ volt: +v });
          $('#jDac').value = '';
        });
        $('#jRead').addEventListener('click', (e) => act(e.currentTarget, async () => { last = await post('/api/cal/read', { target: tg }); renderJog(); }));
        $('#jZero').addEventListener('click', () => jog({ volt: 0 }));
        const mark = (which) => act(null, async () => {
          await post('/api/cal/range-mark', { target: tg, which });
          dirty = false;
        }, `${tg.toUpperCase()} ${which === 'min' ? '최소' : '최대'} 지정`);
        $('#jMin').addEventListener('click', () => mark('min'));
        $('#jMax').addEventListener('click', () => mark('max'));
        this.jog = jog;
        const save = debounce(async () => {
          try { await put('/api/cal/plan', readPlan()); dirty = false; await poll(true); }
          catch (e) { toast(errMsg(e), 'err'); }
        }, 400);
        view.querySelectorAll('.cal3 section:last-child input').forEach(i => i.addEventListener('input', () => { dirty = true; $('#pSaved').textContent = '저장 중…'; save(); }));
        const go = async (e, mode) => {
          const r2 = await startSweep(e.currentTarget, mode);
          if (r2) location.hash = '#/cal/3';
        };
        $('#goSweep').addEventListener('click', (e) => go(e, 'auto'));
        $('#goStep').addEventListener('click', (e) => go(e, 'step'));
        onResize($('#jChart'), drawJog);
        fillPlan(true);
      },
      refresh() {
        renderJog();
        drawJog();
        fillPlan(false);
        const s = S();
        const busy = jobActive();
        view.querySelectorAll('.cal3 button, .cal3 input').forEach(el => { if (!['goSweep', 'goStep', 'hvEn', 'cvEn'].includes(el.id)) el.disabled = !can() || busy; });
        const pv = s.plan_preview;
        const planErr = ['hv', 'cv'].some(t => pv[t].enabled && pv[t].error);
        const none = !pv.hv.enabled && !pv.cv.enabled;
        const needInit = s.mode === 'full' && !s.initialized;
        $('#goSweep').disabled = $('#goStep').disabled = !can() || busy || planErr || none || needInit || !s.backup_at;
        $('#goHelp').textContent = busy ? '자동 작업 진행 중' : needInit ? '① 초기화에서 선형 초기화를 먼저'
          : planErr ? '계획 오류를 고치세요' : none ? 'HV·CV 중 하나 이상' : `${pv.total.count} point · 약 ${Math.ceil(pv.total.est_sec / 60)} 분`;
      },
    };

    function renderJog() {
      const s = S();
      const d = DELTA[tg];
      const jb = $('#jBtns');
      if (jb.dataset.t !== tg) {
        jb.dataset.t = tg;
        jb.innerHTML = d.map(x => `<button class="btn" type="button" data-d="${x}">${x > 0 ? '+' : '−'}${Math.abs(x)} V</button>`).join('');
        jb.querySelectorAll('button').forEach(b => b.addEventListener('click', () => cur.jog({ delta: +b.dataset.d })));
        $('#jIn').step = tg === 'hv' ? 0.1 : 0.01;
      }
      const setv = s.out[tg];
      $('#jV').innerHTML = `${fmt(setv, tg === 'hv' ? 1 : 3)} <span class="small mute" style="font-size:16px">V</span>`;
      const lj = last?.target === tg ? last : [...pts.jog].reverse().find(p => p.target === tg);
      $('#jD').textContent = lj && Math.abs(lj.setv - setv) < 1e-9 ? String(lj.dac) : '—';
      $('#jHelp').textContent = tg === 'hv'
        ? `큰 폭 이동은 서버가 ${snap.limits.ramp_step_v} V 씩 램프합니다. ${s.mode === 'full' && s.initialized ? '선형 초기화 뒤라 설정 V ≈ 공칭 DAC.' : ''}`
        : 'CV 는 DMM 을 CV 출력에 연결한 뒤 조작하세요 (10 V 레인지).';
      const L = lj || {};
      $('#jLive').innerHTML = [
        ['DMM 실측', L.meas !== undefined && L.meas !== null ? `${fmt(L.meas, 4)} V` : (L.dmm_error ? '오류' : '—'), 'var(--accent)', L.dmm_error],
        tg === 'hv' ? [`HV_Vs <span class="mono">raw ${L.raw === undefined || L.raw === null ? '—' : fmt(L.raw, 0)}</span>`,
          L.hv_vs !== undefined && L.hv_vs !== null ? `${fmt(L.hv_vs, 2)} V` : '—', 'var(--tx)', L.sense_error]
          : ['DAC', L.dac ?? '—', 'var(--tx)'],
        ['편차 (실측−설정)', sgn(L.dev, tg === 'hv' ? 3 : 4), 'var(--info-fg)'],
      ].map(([k, v, c, tip]) => `<div title="${esc(tip || '')}"><div class="k">${k}</div><div class="v" style="color:${c}">${esc(v)}</div></div>`).join('');
      if (L.dmm_warn) $('#jHelp').innerHTML = `<span style="color:var(--warn-fg)">${esc(L.dmm_warn)}</span>`;
      const rows = pts.jog.slice(-12).reverse();
      $('#jRows').innerHTML = rows.map(p => `<tr><td class="n">${fmtTime(p.t)}</td>
        <td>${p.target.toUpperCase()}</td><td class="n">${fmt(p.setv, 3)}</td><td class="n">${p.dac ?? '—'}</td>
        <td class="n">${p.meas === null || p.meas === undefined ? '—' : fmt(p.meas, 4)}</td><td class="n">${sgn(p.dev)}</td>
        <td class="n">${p.hv_vs === null || p.hv_vs === undefined ? '—' : fmt(p.hv_vs, 2)}</td><td class="n">${p.raw === null || p.raw === undefined ? '—' : fmt(p.raw, 0)}</td></tr>`).join('')
        || '<tr><td colspan="8" class="mute">조그하면 여기에 쌓입니다</td></tr>';
    }

    function drawJog() {
      const cv = $('#jChart');
      if (!cv) return;
      const s = S();
      const p = pts.jog.filter(x => x.target === tg && x.meas !== null && x.meas !== undefined).map(x => [x.setv, x.meas]).sort((a, b) => a[0] - b[0]);
      const mk = s.range_marks?.[tg] || {};
      $('#jcTitle').textContent = `${tg.toUpperCase()} 조그 기록 — 설정 대비 DMM 실측`;
      xyChart(cv, { height: 340, series: [{ points: p, color: '#E39A3B', dots: 4, width: 1.2 }], ref: 'diag',
        xMin: tg === 'hv' ? 0 : -5, xMax: tg === 'hv' ? Math.max(60, ...p.map(q => q[0] + 10)) : 5,
        yMin: tg === 'hv' ? 0 : -5.5, yMax: tg === 'hv' ? Math.max(60, ...p.map(q => q[1] + 10)) : 5.5,
        vlines: [mk.min !== null && mk.min !== undefined && { x: mk.min, color: '#EDCE6B' }, mk.max !== null && mk.max !== undefined && { x: mk.max, color: '#F0857C' }].filter(Boolean),
        xLabel: '설정 V', yLabel: 'DMM V', emptyText: '아직 조그 기록이 없습니다' });
    }

    function fillPlan(force) {
      const s = S();
      const pl = s.plan, pv = s.plan_preview;
      const focus = document.activeElement;
      const setv = (id, v) => { const el = $('#' + id); if (el && (force || (!dirty && el !== focus))) { if (el.type === 'checkbox') el.checked = !!v; else el.value = v; } };
      if (force || !dirty) {
        for (const t of ['hv', 'cv']) {
          setv(`${t}En`, pl[t].enabled); setv(`${t}Start`, pl[t].start); setv(`${t}End`, pl[t].end); setv(`${t}Step`, pl[t].step);
        }
        setv('hvZero', pl.hv.include_zero);
        setv('pAvg', pl.avg_n); setv('pSettle', pl.settle_ms); setv('pFirst', pl.first_settle_ms ?? 2000); setv('pSense', pl.sense_ms);
      }
      $('#pSaved').textContent = dirty ? '저장 중…' : '저장됨';
      $('#pSaved').className = 'chip ml-auto ' + (dirty ? 'warn' : 'ok');
      for (const t of ['hv', 'cv']) {
        const p = pv[t];
        const mx = snap.limits.no_max;
        $(`#${t}Cnt`).textContent = p.enabled ? `${p.count} / ${mx}` : '사용 안 함';
        $(`#${t}Meter`).className = 'meter' + (p.count > mx ? ' over' : '');
        $(`#${t}Meter`).firstElementChild.style.width = `${Math.min(100, p.count / mx * 100)}%`;
        const L = p.points || [];
        const row = (q, i) => `<div class="row" style="gap:10px"><span style="width:36px;text-align:right">#${i + 1}</span>
          <b style="width:70px;text-align:right">${fmt(q.v, t === 'hv' ? 1 : 2)} V</b><span>→</span><span>${q.dac}</span></div>`;
        $(`#${t}List`).innerHTML = !p.enabled ? '—' : L.length <= 6 ? L.map(row).join('')
          : L.slice(0, 3).map(row).join('') + '<div style="padding-left:46px">…</div>' + L.slice(-2).map((q, k) => row(q, L.length - 2 + k)).join('');
        $(`#${t}Err`).textContent = p.enabled && p.error ? p.error : '';
        const mk = s.range_marks?.[t] || {};
        $(`#${t}Mark`).innerHTML = (mk.min !== null && mk.min !== undefined) || (mk.max !== null && mk.max !== undefined)
          ? `<span class="chip warn">수동</span> 최소 ${mk.min ?? '—'} V · 최대 ${mk.max ?? '—'} V` : '<span class="mute">조그 후 [이 값을 최소로/최대로]</span>';
      }
    }

    function readPlan() {
      const n = (id) => { const v = $('#' + id).value; return v === '' ? null : +v; };
      return {
        hv: { enabled: $('#hvEn').checked, include_zero: $('#hvZero').checked, start: n('hvStart'), end: n('hvEnd'), step: n('hvStep') || null },
        cv: { enabled: $('#cvEn').checked, start: n('cvStart'), end: n('cvEnd'), step: n('cvStep') || null },
        avg_n: n('pAvg'), settle_ms: n('pSettle'), first_settle_ms: Math.max(2000, n('pFirst') ?? 2000), sense_ms: n('pSense'),
      };
    }
  }

  // ══════════════════════════════════════════════════════════════════
  // ③ 자동 측정 (검증 작업도 같은 진행 패널을 쓴다)
  // ══════════════════════════════════════════════════════════════════
  async function startSweep(btn, mode) {
    const s = S(), pv = s.plan_preview;
    if (!await confirmBox(mode === 'step' ? '한 점씩 측정' : '자동 측정',
      `${esc(s.target_label)} · ${pv.total.count} point${mode === 'auto' ? ` · 약 ${Math.ceil(pv.total.est_sec / 60)} 분` : ''}.<br>${mode === 'step'
        ? '포인트마다 출력을 낸 뒤 [측정] 을 기다립니다. 결과를 보고 [다음] 또는 [다시 측정]. 언제든 [자동으로 계속].'
        : '끝까지 자동으로 진행합니다. 도중에 [한 점씩으로] 바꿀 수 있습니다.'}<br>이전 측정점은 지워집니다.`, '시작')) return undefined;
    return act(btn, () => post(`/api/cal/sweep${qs({ mode })}`), mode === 'step' ? '한 점씩 측정 시작' : '자동 측정 시작');
  }

  function jobPanel(kind) {
    return `<section class="panel col" style="gap:10px" id="jobPanel">
      <div class="row" style="gap:12px">
        <span class="chip" id="jbState">대기</span><b id="jbPhase">—</b><span class="mono small mute" id="jbCount"></span>
        <span class="chip gray" id="jbMode"></span>
        <span class="small mute ml-auto" id="jbTime"></span>
        <button class="btn sm" type="button" id="jbToStep">한 점씩으로</button>
        <button class="btn sm" type="button" id="jbPause">일시 정지</button>
        <button class="btn sm" type="button" id="jbResume">재개</button>
        <button class="btn sm danger" type="button" id="jbAbort">중단 · 0 V</button>
      </div>
      <div class="progress"><i id="jbBar" style="width:0"></i></div>
      <div id="jbStep"></div>
      <div id="jbBanner"></div>
      ${kind === 'sweep' ? `<div class="f2" id="jbStart">
        <button class="btn primary lg" type="button" id="jbGoAuto">자동 측정 시작</button>
        <button class="btn lg" type="button" id="jbGoStep" style="color:var(--warn-fg);border-color:var(--warn-line);background:var(--warn-bg)">한 점씩 측정 시작</button></div>` : ''}
      <div class="small mono dim" id="jbMsg"></div>
    </section>`;
  }

  function wireJob() {
    $('#jbPause').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/job/pause')));
    $('#jbResume').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/job/resume')));
    $('#jbToStep').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/job/step'), '다음 포인트부터 한 점씩'));
    $('#jbAbort').addEventListener('click', async (e) => {
      if (!await confirmBox('작업 중단', '측정을 멈추고 HV·CV 를 0 V 로 내립니다. 이미 잰 점은 남습니다.', '중단', true)) return;
      act(e.currentTarget, () => post('/api/cal/job/abort'), '중단');
    });
    if ($('#jbGoAuto')) {
      $('#jbGoAuto').addEventListener('click', (e) => startSweep(e.currentTarget, 'auto'));
      $('#jbGoStep').addEventListener('click', (e) => startSweep(e.currentTarget, 'step'));
    }
  }

  // 한 점씩 — 측정 대기 / 결과 확인 패널
  function renderStep(j) {
    const box = $('#jbStep');
    const st = j?.state;
    if (st !== 'wait_point' && st !== 'wait_next') { box.innerHTML = ''; box.dataset.k = ''; return; }
    const p = j.point || {}, L = j.last || {};
    const key = `${st}:${p.idx}:${L.seq ?? ''}`;
    if (box.dataset.k === key) return;
    box.dataset.k = key;
    const tg = p.target || S().tg, d = tg === 'hv' ? 3 : 4;
    const vk = j.kind === 'verify';
    const info = `<div class="t3" style="grid-template-columns:repeat(4,minmax(0,1fr))">
      <div><div class="k">포인트</div><div class="v">${p.idx ?? '—'} / ${j.n}</div></div>
      <div><div class="k">${vk ? '검증 설정' : '공칭'}</div><div class="v">${fmt(p.nominal, tg === 'hv' ? 1 : 2)} V</div></div>
      <div><div class="k">설정 (보낸 값)</div><div class="v">${fmt(p.setv, d)} V</div></div>
      <div><div class="k">DAC</div><div class="v">${p.dac ?? '—'}</div></div></div>`;
    if (st === 'wait_point') {
      box.innerHTML = `<div class="col" style="gap:10px;padding:13px;border-radius:10px;background:#221C12;border:1px solid var(--warn-line)">
        <div class="row"><b style="color:var(--warn-fg)">측정 대기</b><span class="small dim">출력이 나간 상태입니다. 안정되면 [측정]</span>
          <span class="mono small ml-auto" id="jbPeek"></span></div>
        ${info}
        <div class="row" style="gap:8px">
          <button class="btn primary lg grow" type="button" data-cmd="measure">측정</button>
          <button class="btn lg" type="button" id="jbPeekBtn">DMM 확인</button>
          <button class="btn lg" type="button" data-cmd="skip">건너뛰기</button>
          <button class="btn lg" type="button" data-cmd="auto">자동으로 계속</button></div></div>`;
    } else {
      const dev = vk ? L.err : L.dev;
      box.innerHTML = `<div class="col" style="gap:10px;padding:13px;border-radius:10px;background:var(--inset);border:1px solid ${L.warn ? 'var(--err-line)' : 'var(--ok-line)'}">
        <div class="row"><b style="color:${L.warn ? 'var(--err-fg)' : 'var(--ok-fg)'}">결과 확인</b>
          <span class="small dim">${L.warn ? esc(L.warn) : '좋으면 [다음], 이상하면 [다시 측정]'}</span></div>
        ${info}
        <div class="t3" style="grid-template-columns:repeat(4,minmax(0,1fr))">
          <div><div class="k">DMM 실측</div><div class="v" style="color:var(--accent)">${fmt(L.meas, d + 1)} V</div></div>
          <div><div class="k">${vk ? '오차 (실측 − 설정)' : '편차 (실측 − 설정)'}</div><div class="v" style="color:var(--info-fg)">${sgn(dev, d)} V</div></div>
          <div><div class="k">σ</div><div class="v">${fmt((L.sd || 0) * 1000, 2)} mV</div></div>
          <div><div class="k">${tg === 'hv' ? (vk ? 'HV_Vs · 표시 오차' : 'HV_Vs · raw') : '—'}</div><div class="v" style="font-size:13px">${tg === 'hv'
            ? `${fmt(L.hv_vs, 2)} · ${vk ? sgn(L.disp_err, 3) : fmt(L.raw, 0)}` : ''}</div></div></div>
        <div class="row" style="gap:8px">
          <button class="btn primary lg grow" type="button" data-cmd="next">다음 포인트 →</button>
          <button class="btn lg" type="button" data-cmd="redo">다시 측정</button>
          <button class="btn lg" type="button" data-cmd="auto">자동으로 계속</button></div></div>`;
    }
    box.querySelectorAll('[data-cmd]').forEach(b => {
      b.disabled = !can();
      b.addEventListener('click', (e) => act(e.currentTarget, () => post(`/api/cal/job/${b.dataset.cmd}`)));
    });
    const pk = box.querySelector('#jbPeekBtn');
    if (pk) pk.addEventListener('click', (e) => act(e.currentTarget, async () => {
      const r2 = await post('/api/cal/read', { avg_n: 2 });
      $('#jbPeek').innerHTML = r2.meas === null || r2.meas === undefined ? esc(r2.dmm_error || '—')
        : `DMM <b style="color:var(--accent)">${fmt(r2.meas, d + 1)} V</b> · 편차 ${sgn(r2.dev, d)}${r2.hv_vs !== undefined && r2.hv_vs !== null ? ` · HV_Vs ${fmt(r2.hv_vs, 2)}` : ''}`;
    }));
  }

  function refreshJob(kind) {
    const j = job();
    const mine = j && j.kind === kind;
    const st = mine ? j.state : null;
    $('#jbState').textContent = st ? JOB_STATE[st] : '대기';
    $('#jbState').className = 'chip ' + (st ? JOB_CHIP[st] : 'gray');
    $('#jbPhase').textContent = mine ? (j.phase || (kind === 'sweep' ? '측정' : '검증')) : (kind === 'sweep' ? `${S().target_label} 측정 전` : '검증 전');
    $('#jbCount').textContent = mine ? `${j.i} / ${j.n}` : '';
    $('#jbMode').textContent = mine ? (j.mode === 'step' ? '한 점씩' : '자동') : '';
    $('#jbMode').classList.toggle('hidden', !mine);
    $('#jbBar').style.width = mine && j.n ? `${j.i / j.n * 100}%` : '0';
    if (mine) {
      const el = ((j.finished || Date.now() / 1000) - j.started);
      const rem = j.i && jobActive() && j.mode !== 'step' ? el / j.i * (j.n - j.i) : 0;
      $('#jbTime').innerHTML = `경과 <span class="mono">${mmss(el)}</span>${rem ? ` · 남은 <span class="mono">≈ ${mmss(rem)}</span>` : ''}`;
    } else $('#jbTime').textContent = '';
    const act_ = mine && jobActive();
    $('#jbPause').classList.toggle('hidden', !(act_ && st === 'running' && j.mode !== 'step'));
    $('#jbResume').classList.toggle('hidden', !(act_ && st === 'paused'));
    $('#jbToStep').classList.toggle('hidden', !(act_ && j.mode !== 'step' && st === 'running'));
    $('#jbAbort').classList.toggle('hidden', !act_);
    ['jbPause', 'jbResume', 'jbAbort', 'jbToStep'].forEach(id => { $('#' + id).disabled = !can(); });
    if ($('#jbStart')) {
      const s = S();
      $('#jbStart').classList.toggle('hidden', !!jobActive());
      const needInit = s.mode === 'full' && !s.initialized;
      const pv = s.plan_preview[s.tg];
      const bad = !can() || needInit || !s.backup_at || !pv.enabled || !!pv.error;
      $('#jbGoAuto').disabled = $('#jbGoStep').disabled = bad;
      $('#jbGoAuto').title = needInit ? '① 초기화에서 선형 초기화를 먼저' : !s.backup_at ? '백업 먼저' : pv.error || '';
    }
    renderStep(mine ? j : null);
    const bn = $('#jbBanner');
    if (mine && st === 'wait_user') {
      if (!bn.querySelector('#jbCont')) {
        bn.innerHTML = `<div class="banner warn"><b>확인 필요</b><span id="jbWait"></span>
          <button class="btn sm primary ml-auto" type="button" id="jbCont">배선 옮김 — 계속</button></div>`;
        $('#jbCont').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/job/continue')));
      }
      $('#jbWait').textContent = j.wait || '';
    } else if (mine && (st === 'aborted' || st === 'failed')) {
      bn.innerHTML = `<div class="banner err"><b>${JOB_STATE[st]}</b><span>${esc(j.error || '')}</span></div>`;
    } else if (mine && st === 'done') {
      bn.innerHTML = kind === 'sweep'
        ? `<div class="banner ok"><b>측정 완료</b><span>${S().counts.points} point</span><a class="btn sm primary ml-auto" href="#/cal/4">저장 단계로 →</a></div>`
        : `<div class="banner ok"><b>검증 완료</b><span>오른쪽에서 합격 / 불합격을 판정하세요</span></div>`;
    } else if (j && jobActive() && !mine) {
      bn.innerHTML = `<div class="banner info">${j.kind === 'sweep' ? '측정' : '검증'} 작업이 진행 중입니다 — <a href="#/cal/${j.kind === 'sweep' ? 3 : 5}">보기</a></div>`;
    } else if (!st && kind === 'sweep') {
      bn.innerHTML = `<div class="banner info txt" style="font-size:12px"><b>한 점씩 측정</b> — 포인트마다 출력을 낸 뒤 멈춥니다. [DMM 확인] 으로 안정됐는지 보고 [측정] → 결과를 보고 [다음] / [다시 측정]. 도중에 [자동으로 계속] 가능.</div>`;
    } else bn.innerHTML = '';
    $('#jbMsg').textContent = mine ? (j.msg || '') : '';
  }

  function page3() {
    const view3 = S().target;
    return {
      build() {
        body().innerHTML = `
        <div class="calL" style="grid-template-columns:320px minmax(0,1fr) 340px">
          <section class="panel col" style="gap:10px">
            <h2>측정 계획</h2>
            <div class="col" id="sPlan" style="gap:7px"></div>
            <a class="small" href="#/cal/2">범위 바꾸기 →</a>
            <div class="banner info txt" style="font-size:11.5px"><b>${esc(S().target_label)}</b> — ${S().tg === 'cv' ? 'CV 출력만 움직입니다 (HV 0 V 유지). DMM 10 V 레인지.' : S().target === 'HV_VS' ? '보정된 HV 경로로 공칭 전압을 내고 HV_Vs 를 모읍니다. DMM 1000 V 레인지.' : 'HV 출력만 움직입니다 (CV 0 V 유지). DMM 1000 V 레인지.'}</div>
            <div class="label" style="margin-top:6px">자동 중단 조건</div>
            <div class="col small dim" style="gap:5px;line-height:1.5">
              <div>· DMM 무응답 · 과입력</div><div>· 브리지 · UART 무응답</div>
              <div>· |실측 − 설정| &gt; HV ${snap.limits.dev_limit_hv} V / CV ${snap.limits.dev_limit_cv} V</div>
              <div>· 실측 · ADC 역전</div><div>· HV &gt; ${snap.limits.hv_max + 5} V</div>
              <div style="color:var(--warn-fg)">→ 즉시 0 V, 잰 점은 보존</div></div>
          </section>
          <div class="col" style="gap:16px;min-width:0">
            ${jobPanel('sweep')}
            <section class="panel col" style="gap:6px">
              <div class="row"><h2 id="sTitle">—</h2><span class="small mute" id="sSub"></span>
                <span class="chip warn ml-auto">${esc(S().target_label)}</span></div>
              <canvas class="calcv" id="sChart" style="height:250px"></canvas>
              <div class="row"><h3 style="font-size:12.5px">편차 (실측 − 설정)</h3><span class="small mute" id="sDevSum"></span></div>
              <canvas class="calcv" id="sDev" style="height:140px"></canvas>
            </section>
            <section class="panel">
              <div class="row" style="margin-bottom:8px"><h2>측정 로그</h2><span class="small mute" id="sLogSub"></span>
                <a class="btn sm ml-auto" id="sCsv" target="_blank" rel="noopener">CSV</a></div>
              <div class="tbl-wrap logscroll" id="sLogWrap"><table class="t fixed"><thead><tr><th class="n">#</th><th>대상</th><th class="n">공칭 (V)</th><th class="n">설정 (V)</th><th class="n">DAC</th>
                <th class="n">DMM (V)</th><th class="n">σ (mV)</th><th class="n">HV_Vs</th><th class="n">ADC raw</th><th class="n">편차 (V)</th></tr></thead><tbody id="sRows"></tbody></table></div>
            </section>
          </div>
          <section class="panel col" style="gap:10px">
            <h2>이벤트</h2>
            <div class="evlist" id="sEv"></div>
          </section>
        </div>`;
        wireJob();
        onResize($('#sChart'), draw);
      },
      refresh() {
        const s = S();
        refreshJob('sweep');
        const pv = s.plan_preview;
        $('#sPlan').innerHTML = [['HV', pv.hv, s.plan.hv], ['CV', pv.cv, s.plan.cv]].filter(([n]) => n.toLowerCase() === s.tg).map(([n, p, c]) => `
          <div class="chk ${p.enabled ? '' : ''}"><span class="m">${n[0]}</span>
            <span>${n} ${p.enabled ? `<span class="mono small dim">${c.include_zero && n === 'HV' ? '0 + ' : ''}${c.start}~${c.end} V / ${c.step} V</span>` : '<span class="small mute">사용 안 함</span>'}</span>
            <span class="v">${p.enabled ? p.count + ' p' : ''}</span></div>`).join('')
          + `<div class="chk"><span class="m">D</span><span>DMM 평균 ${s.plan.avg_n} · 안정화 첫 점 ${s.plan.first_settle_ms ?? 2000} / 각 점 ${s.plan.settle_ms} ms</span><span class="v">${s.tg === 'hv' ? `HV_Vs ${s.plan.sense_ms} ms` : `${snap.limits.dmm_range_cv} V 레인지`}</span></div>`;
        $('#sEv').innerHTML = (s.events || []).map(e => `<div class="ev"><span class="dot ${LVL_DOT[e.level] || 'idle'}"></span>
          <div><div class="tx">${esc(e.msg)}</div><div class="tm">${fmtTime(e.t)}</div></div></div>`).join('');
        // 2026-11-14: 이번 측정 전부 (최신이 위) — 표 안에서 스크롤
        const rows = pts.sweep.slice().reverse();
        $('#sLogSub').textContent = `${pts.sweep.length} point · 최신이 위`;
        $('#sCsv').href = csvUrl(`/api/cal/history/${s.id}/export.csv`);
        $('#sRows').innerHTML = rows.map((p, i) => `<tr class="${i === 0 && jobActive() ? 'sel' : ''}"><td class="n">${p.seq ?? ''}</td><td>${p.target.toUpperCase()}</td>
          <td class="n">${fmt(p.nominal, 2)}</td><td class="n">${fmt(p.setv, 3)}</td><td class="n">${p.dac}</td><td class="n">${fmt(p.meas, 4)}</td>
          <td class="n">${fmt((p.sd || 0) * 1000, 2)}</td><td class="n">${p.hv_vs === undefined || p.hv_vs === null ? '—' : fmt(p.hv_vs, 2)}</td>
          <td class="n">${p.raw === undefined || p.raw === null ? '—' : fmt(p.raw, 1)}</td><td class="n" style="color:var(--info-fg)">${sgn(p.dev)}</td></tr>`).join('')
          || '<tr><td colspan="10" class="mute">아직 측정점이 없습니다</td></tr>';
        draw();
      },
    };

    function draw() {
      const s = S();
      if (!s || !$('#sChart')) return;
      const tg = view3 === 'CV_DAC' ? 'cv' : 'hv';
      const P = pts.sweep.filter(p => p.target === tg);
      let main, xl, yl, dev;
      if (view3 === 'HV_VS') {
        main = P.filter(p => p.raw !== null && p.raw !== undefined).map(p => [p.raw, p.meas]);
        xl = 'ADC raw'; yl = 'DMM V';
        $('#sTitle').textContent = 'HV_ADC — ADC raw 대비 DMM 실측'; $('#sSub').textContent = 'HV_Vs 를 VS 테이블로 역산';
        const fs = 4095;
        dev = P.filter(p => p.raw !== null && p.raw !== undefined).map(p => [p.meas, p.hv_vs - p.meas]);
        $('#sDevSum').textContent = 'HV_Vs 표시 − 실측';
        xyChart($('#sChart'), { height: 250, series: [{ points: main, color: '#6FA8DC', last: true }], xLabel: xl, yLabel: yl,
          xMin: 0, xMax: fs, yMin: 0, emptyText: 'HV 측정점 없음' });
      } else {
        main = P.map(p => [p.setv, p.meas]);
        dev = P.map(p => [p.setv, p.dev]);
        $('#sTitle').textContent = `${view3} — 설정 대비 DMM 실측`; $('#sSub').textContent = '점선은 1 : 1';
        $('#sDevSum').textContent = dev.length ? `최대 ${sgn(dev.reduce((m, p) => Math.abs(p[1]) > Math.abs(m) ? p[1] : m, 0))} V` : '';
        xyChart($('#sChart'), { height: 250, series: [{ points: main, color: '#E39A3B', last: true }], ref: 'diag', xLabel: '설정 V', yLabel: 'DMM V',
          xMin: tg === 'hv' ? 0 : -5, xMax: tg === 'hv' ? 200 : 5, yMin: tg === 'hv' ? 0 : -5.5, yMax: tg === 'hv' ? 205 : 5.5,
          emptyText: `${tg.toUpperCase()} 측정점 없음` });
      }
      xyChart($('#sDev'), { height: 140, series: [{ points: dev, color: '#6FA8DC', last: true, dots: 2 }], ref: 'zero', symmetric: true,
        xMin: view3 === 'HV_VS' ? 0 : tg === 'hv' ? 0 : -5, xMax: view3 === 'HV_VS' || tg === 'hv' ? 200 : 5, emptyText: '' });
    }
  }

  // ══════════════════════════════════════════════════════════════════
  // ④ 저장
  // ══════════════════════════════════════════════════════════════════
  function page4() {
    let sel = null;
    return {
      build() {
        body().innerHTML = `
        <div class="col" style="gap:16px">
          <div class="row"><h2>새 테이블</h2><span class="small mute">측정점으로 만든 테이블 — 검사 통과한 것만 F/W 에 씁니다</span>
            <button class="btn ml-auto" type="button" id="bBuild">테이블 만들기 · 다시 만들기</button></div>
          <div class="cards3" id="bCards"></div>
          <div class="cal2c">
            <div class="col" style="gap:16px;min-width:0">
              <section class="panel col" style="gap:6px">
                <div class="row"><h2 id="bTitle">—</h2><span class="small mute" id="bSub"></span>
                  <div class="row ml-auto small" style="gap:14px"><span><span class="sw" style="background:#E39A3B;display:inline-block;width:14px;height:3px"></span> 새 테이블</span>
                  <span><span class="sw" style="background:#6FA8DC;display:inline-block;width:14px;height:3px"></span> 이전 (백업)</span></div></div>
                <canvas class="calcv" id="bChart" style="height:300px"></canvas>
              </section>
              <section class="panel">
                <div class="row" style="margin-bottom:8px"><h2>테이블 값</h2><span class="small mute" id="bTblSub"></span></div>
                <div class="tbl-wrap" style="max-height:330px"><table class="t fixed"><thead id="bHead"></thead><tbody id="bRows"></tbody></table></div>
              </section>
            </div>
            <section class="panel col" style="gap:12px">
              <h2>저장 전 검사</h2>
              <div class="col" id="bChecks" style="gap:7px"></div>
              <div class="label" style="margin-top:4px">F/W 에 쓸 테이블</div>
              <div class="col" id="bPick" style="gap:6px"></div>
              <textarea id="bMemo" rows="2" placeholder="보정 메모 (예: 교체한 HV 모듈, 온도)" aria-label="보정 메모"></textarea>
              <button class="btn primary lg" type="button" id="bSave">F/W 에 저장 · CAL_WRITE</button>
              <div class="small mute" style="text-align:center">쓴 뒤 CAL_QUERY 로 되읽어 같은지 확인합니다. 한도 ${snap.limits.no_max} point</div>
              <div id="bSaved"></div>
              <a class="btn" href="#/cal/5">검증으로 →</a>
            </section>
          </div>
        </div>`;
        $('#bBuild').addEventListener('click', (e) => act(e.currentTarget, () => post('/api/cal/build'), '새 테이블 · 검사 완료'));
        $('#bSave').addEventListener('click', async (e) => {
          const types = [...view.querySelectorAll('[data-save]:checked')].map(c => c.dataset.save);
          if (!types.length) { toast('저장할 테이블을 고르세요', 'warn'); return; }
          if (!await confirmBox('F/W 에 저장', `${types.join(' · ')} 를 EEPROM 에 씁니다.<br>이전 값은 세션 백업에 있습니다.`, '저장')) return;
          act(e.currentTarget, () => post('/api/cal/save', { types, memo: $('#bMemo').value.trim() || null }), 'F/W 저장 · 되읽기 일치');
        });
        onResize($('#bChart'), draw);
        $('#bMemo').value = S().memo || '';
        if (!Object.keys(S().new || {}).length && S().counts.points && can() && !jobActive())
          act(null, () => post('/api/cal/build'));
      },
      refresh() {
        const s = S();
        const nw = s.new || {}, bk = s.backup || {}, info = s.build_info || {};
        const types = TYPES.filter(t => nw[t]);
        if (!sel || !nw[sel]) sel = types[0] || null;
        $('#bCards').innerHTML = types.length ? types.map(t => {
          const ch = info[t]?.checks || [];
          const err = ch.filter(c => c.level === 'err').length, warn = ch.filter(c => c.level === 'warn').length;
          const dev = ch.find(c => c.key === 'deviation');
          const n = nw[t];
          return `<button type="button" class="tcard ${t === sel ? 'on' : ''}" data-t="${t}">
            <div class="row" style="width:100%"><span class="nm">${TYPE_LABEL[t]}</span>
              <span class="ml-auto chip ${err ? 'err' : warn ? 'warn' : 'ok'}">${err ? `오류 ${err}` : warn ? `경고 ${warn}` : '검사 통과'}</span>
              ${s.saved?.[t] ? '<span class="chip ok">저장됨</span>' : ''}</div>
            <div class="g4" style="width:100%">
              <div><div class="k">새 테이블</div><div class="v">${n.no} p</div></div>
              <div><div class="k">이전</div><div class="v" style="color:var(--tx-dim)">${bk[t]?.no ?? '—'} p</div></div>
              <div><div class="k">최대 편차</div><div class="v" style="color:var(--info-fg)">${dev ? esc(dev.value.replace('최대 ', '')) : '—'}</div></div>
              <div><div class="k">X 범위</div><div class="v" style="font-size:12px">${fmt(n.x[0], t === 'HV_VS' ? 0 : 2)} ~ ${fmt(n.x[n.no - 1], t === 'HV_VS' ? 0 : 2)}</div></div>
            </div></button>`;
        }).join('') : `<div class="panel empty-state" style="grid-column:1/-1">${s.counts.points ? '[테이블 만들기] 를 누르세요' : '측정점이 없습니다 — ③ 자동 측정 먼저'}</div>`;
        view.querySelectorAll('.tcard').forEach(b => b.addEventListener('click', () => { sel = b.dataset.t; cur.refresh(); }));
        const ch = sel ? info[sel]?.checks || [] : [];
        const mg = sel ? info[sel]?.merge : null;
        $('#bChecks').innerHTML = (sel ? `<div class="small mute">${TYPE_LABEL[sel]}</div>` : '') + ch.map(c => `
          <div class="chk ${c.level === 'ok' ? 'ok' : c.level === 'warn' ? 'warn' : 'bad'}"><span class="m">${c.level === 'ok' ? '✓' : '!'}</span>
          <span>${esc(c.label)}</span><span class="v">${esc(c.value)}</span></div>`).join('')
          + (mg ? `<div class="banner info txt" style="font-size:11.5px">일부 구간 병합 — 구간 ${fmt(mg.range[0], 2)} ~ ${fmt(mg.range[1], 2)} · 기존 ${mg.removed} 점 교체 · ${mg.kept} 점 유지 · 새 ${mg.added} 점</div>` : '');
        const pick = $('#bPick');
        if (pick.dataset.k !== types.join()) {
          pick.dataset.k = types.join();
          pick.innerHTML = types.map(t => {
            const err = (info[t]?.checks || []).some(c => c.level === 'err');
            return `<label class="chk" style="cursor:pointer"><input type="checkbox" data-save="${t}" ${err ? 'disabled' : 'checked'}>
              <span class="mono">${t}</span><span class="v">${err ? '검사 오류' : `${nw[t].no} p`}</span></label>`;
          }).join('') || '<div class="small mute">—</div>';
        }
        $('#bSave').disabled = !can() || !types.length || jobActive();
        $('#bBuild').disabled = !can() || !s.counts.points || jobActive();
        const sv = Object.entries(s.saved || {});
        $('#bSaved').innerHTML = sv.length ? `<div class="banner ok">F/W 저장 · 되읽기 일치 — ${sv.map(([k, t]) => `${k} ${fmtTime(t)}`).join(' · ')}</div>` : '';
        draw();
        // 표
        if (sel) {
          const n = nw[sel], dac = sel !== 'HV_VS';
          $('#bHead').innerHTML = `<tr><th class="n">#</th><th class="n">${dac ? 'X 실측 (V)' : 'X ADC raw'}</th><th class="n">${dac ? 'Y DAC' : 'Y 실측 (V)'}</th>
            <th class="n">공칭 (V)</th><th class="n">편차 (V)</th></tr>`;
          $('#bTblSub').textContent = `${TYPE_LABEL[sel]} · ${n.no} point · X 오름차순`;
          $('#bRows').innerHTML = n.x.map((x, i) => {
            const y = n.y[i];
            const nom = dac ? nomV(sel, y) : vsNom(s, x);
            const dv = dac ? x - nom : y - nom;
            return `<tr><td class="n">${i + 1}</td><td class="n">${fmt(x, dac ? 4 : 0)}</td><td class="n">${fmt(y, dac ? 0 : 4)}</td>
              <td class="n">${fmt(nom, 3)}</td><td class="n" style="color:var(--info-fg)">${sgn(dv)}</td></tr>`;
          }).join('');
        } else { $('#bHead').innerHTML = ''; $('#bRows').innerHTML = ''; }
      },
    };

    function devPts(t, tb, adc) {
      if (!tb) return [];
      return tb.x.map((x, i) => t === 'HV_VS' ? [x * 200 / 4095, tb.y[i] - x * 200 / 4095]
        : [nomV(t, tb.y[i]), x - nomV(t, tb.y[i])]).filter(p => !(t !== 'CV_DAC' && p[0] < 0.01));
    }

    function draw() {
      const s = S();
      if (!s || !$('#bChart')) return;
      $('#bTitle').textContent = sel ? `${TYPE_LABEL[sel]} — 공칭 대비 편차` : '—';
      $('#bSub').textContent = sel === 'HV_VS' ? 'x 공칭 V (raw × 200 / FS) · y 표시 − 공칭' : 'x DAC 의 공칭 V · y 실측 − 공칭';
      xyChart($('#bChart'), { height: 300, ref: 'zero', xLabel: '공칭 V', yLabel: '편차 V',
        series: sel ? [{ points: devPts(sel, s.backup?.[sel], s.adc), color: '#6FA8DC', dots: 3, width: 1.5, label: '이전 (백업)' },
          { points: devPts(sel, s.new?.[sel], s.adc), color: '#E39A3B', dots: 2.5, label: '새 테이블' }] : [],
        emptyText: '새 테이블 없음' });
    }
  }

  // ══════════════════════════════════════════════════════════════════
  // ⑤ 검증
  // ══════════════════════════════════════════════════════════════════
  function page5() {
    const vt = S().tg;
    let dirty = false;
    return {
      build() {
        const c = S().verify_cfg;
        body().innerHTML = `
        <div class="cal3" style="grid-template-columns:360px minmax(0,1fr) 400px">
          <section class="panel col" style="gap:12px">
            <div class="row"><h2>검증 설정</h2><span class="small mute">보정된 경로로 출력</span></div>
            ${['hv', 'cv'].map(t => `
            <div class="inset col" style="padding:12px;gap:8px;${t === vt ? '' : 'display:none'}">
              <label class="row"><input type="checkbox" id="v${t}En" disabled>
                <b>${esc(S().target_label)} — ${S().target === 'HV_VS' ? 'HV_Vs 표시 오차' : `${t.toUpperCase()} 출력 오차`}</b></label>
              <div class="small mute">${t === 'hv' ? 'PARAM_SET(HV) → DMM · HV_Vs' : 'PARAM_SET(CV) → DMM'}</div>
              <div class="f3">
                <div><label class="fl" for="v${t}S">시작 (V)</label><input type="number" id="v${t}S" step="${t === 'hv' ? 1 : 0.05}"></div>
                <div><label class="fl" for="v${t}E">끝 (V)</label><input type="number" id="v${t}E" step="${t === 'hv' ? 1 : 0.05}"></div>
                <div><label class="fl" for="v${t}P">간격 (V)</label><input type="number" id="v${t}P" step="${t === 'hv' ? 1 : 0.05}" min="0"></div>
              </div></div>`).join('')}
            <div class="small mute">보정 포인트 사이 중간값 (예: HV 31, 39, 47 …) 으로 두면 보간 오차까지 봅니다.</div>
            <div class="f2">
              <div><label class="fl" for="vFirst">초기 안정화 (ms) · 첫 점</label><input type="number" id="vFirst" step="500" min="2000" max="60000"></div>
              <div><label class="fl" for="vSettle">안정화 (ms) · 각 점</label><input type="number" id="vSettle" step="50" min="0"></div>
            </div>
            <div class="f2">
              <div><label class="fl" for="vAvg">DMM 평균 (회)</label><input type="number" id="vAvg" min="1" max="100"></div>
            </div>
            <div class="f2"><button class="btn primary lg" type="button" id="vRun">검증 — 자동</button>
              <button class="btn lg" type="button" id="vRunStep" style="color:var(--warn-fg);border-color:var(--warn-line);background:var(--warn-bg)">검증 — 한 점씩</button></div>
            <div class="small mute" style="text-align:center">단독 실행 가능 — 정기 점검은 세션을 시작한 뒤 바로 이 단계로</div>
          </section>
          <div class="col" style="gap:16px;min-width:0">
            ${jobPanel('verify')}
            <section class="panel col" style="gap:6px">
              <div class="row"><h2 id="vTitle">—</h2><span class="small mute" id="vSub"></span>
                <span class="chip warn ml-auto">${esc(S().target_label)}</span></div>
              <canvas class="calcv" id="vChart" style="height:300px"></canvas>
            </section>
            <section class="panel">
              <div class="row" style="margin-bottom:8px"><h2>포인트별 결과</h2><span class="small mute" id="vCnt"></span></div>
              <div class="tbl-wrap" style="max-height:300px"><table class="t fixed"><thead id="vHead"></thead><tbody id="vRows"></tbody></table></div>
            </section>
          </div>
          <section class="panel col" style="gap:12px">
            <div class="row"><h2>결과 요약</h2><span class="small mute ml-auto" id="vWhen"></span></div>
            <div class="t2" id="vSum"></div>
            <div class="small mute">자동 허용 오차는 아직 두지 않습니다 — 사용자가 판정합니다.</div>
            <h2 style="margin-top:4px">판정</h2>
            <div class="f2"><button class="btn ok lg" type="button" id="jPass">합격</button><button class="btn danger lg" type="button" id="jFail">불합격</button></div>
            <textarea id="jMemo" rows="3" placeholder="판정 메모 (예: 170 V 이상 편차 증가 — 상단 구간 재보정)" aria-label="판정 메모"></textarea>
            <div id="jNow"></div>
            <div class="col" style="gap:8px;padding:12px 13px;border-radius:9px;background:#221C12;border:1px solid var(--warn-line)">
              <b style="color:var(--warn-fg)">일부 구간 재보정</b>
              <div class="f3">
                <div><label class="fl" for="rF">시작 (V)</label><input type="number" id="rF" value="${vt === 'hv' ? 170 : -1}" step="${vt === 'hv' ? 1 : 0.1}"></div>
                <div><label class="fl" for="rT">끝 (V)</label><input type="number" id="rT" value="${vt === 'hv' ? 200 : 1}" step="${vt === 'hv' ? 1 : 0.1}"></div>
                <div><label class="fl" for="rS">간격 (V)</label><input type="number" id="rS" value="${vt === 'hv' ? 2 : 0.1}" step="${vt === 'hv' ? 0.5 : 0.01}"></div>
              </div>
              <div class="small dim">이 세션을 닫고 같은 장비로 <b>일부 구간</b> 세션을 새로 엽니다 (초기화 없음, 기존 테이블에 병합).</div>
              <button class="btn primary" type="button" id="rGo">이 구간으로 재보정 →</button>
            </div>
          </section>
        </div>`;
        wireJob();
        const fill = () => {
          for (const t of ['hv', 'cv']) {
            $(`#v${t}En`).checked = !!c[t].enabled; $(`#v${t}S`).value = c[t].start; $(`#v${t}E`).value = c[t].end; $(`#v${t}P`).value = c[t].step;
          }
          $('#vAvg').value = c.avg_n; $('#vSettle').value = c.settle_ms; $('#vFirst').value = c.first_settle_ms ?? 2000;
        };
        fill();
        view.querySelectorAll('.cal3 > section:first-child input').forEach(i => i.addEventListener('input', () => { dirty = true; }));
        const runV = async (e, mode) => {
          const n = (id) => +$('#' + id).value;
          const bodyV = { avg_n: n('vAvg'), settle_ms: n('vSettle'), first_settle_ms: Math.max(2000, n('vFirst') || 2000) };
          for (const t of ['hv', 'cv']) bodyV[t] = { enabled: $(`#v${t}En`).checked, start: n(`v${t}S`), end: n(`v${t}E`), step: n(`v${t}P`) };
          if (!Object.keys(S().saved || {}).length && !await confirmBox('검증 실행', '이 세션에서 아직 F/W 에 저장하지 않았습니다. 지금 F/W 테이블로 검증합니다.', '실행')) return;
          const ok = await act(e.currentTarget, () => post(`/api/cal/verify${qs({ mode })}`, bodyV), mode === 'step' ? '한 점씩 검증 시작' : '검증 시작');
          if (ok) dirty = false;
        };
        $('#vRun').addEventListener('click', (e) => runV(e, 'auto'));
        $('#vRunStep').addEventListener('click', (e) => runV(e, 'step'));
        const judge = (v) => act(null, () => post('/api/cal/judge', { verdict: v, memo: $('#jMemo').value.trim() }), v === 'pass' ? '합격 기록' : '불합격 기록');
        $('#jPass').addEventListener('click', () => judge('pass'));
        $('#jFail').addEventListener('click', () => judge('fail'));
        $('#jMemo').value = S().memo || '';
        $('#rGo').addEventListener('click', async (e) => {
          const s = S();
          const from = +$('#rF').value, to = +$('#rT').value, st = +$('#rS').value;
          if (!(to > from && st > 0)) { toast('구간을 확인하세요', 'warn'); return; }
          if (!await confirmBox('일부 구간 재보정', `이 세션을 종료하고 AOS ${id2(s.device_id)} ${esc(s.target_label)} 를 ${from} ~ ${to} V (간격 ${st} V) 일부 구간 보정으로 새로 시작합니다.${
            s.verdict ? '' : '<br><b style="color:var(--warn-fg)">이 세션의 판정을 아직 입력하지 않았습니다.</b>'}`, '진행')) return;
          sessionStorage.setItem(PARTIAL_KEY, JSON.stringify({ device_id: s.device_id, target: s.target, sn: s.sn, from, to, step: st }));
          const ok = await act(e.currentTarget, () => del('/api/cal/session'));
          if (ok !== undefined) location.hash = '#/cal/1';
        });
        onResize($('#vChart'), draw);
      },
      refresh() {
        const s = S();
        refreshJob('verify');
        const vs = s.verify_summary || {};
        const V = (o, k, d, u = ' V') => o && o[k] !== undefined && o[k] !== null ? sgn(o[k], d) + u : '—';
        $('#vSum').innerHTML = ({
          HV_DAC: [['HV 출력 최대 오차', V(vs.hv, 'max_err', 3), 'var(--warn-fg)'], ['HV 출력 평균 |오차|', vs.hv ? fmt(vs.hv.avg_abs_err, 3) + ' V' : '—'],
            ['HV 최대 오차율', V(vs.hv, 'max_pct', 3, ' %')], ['포인트', vs.hv ? vs.hv.n : '—']],
          HV_VS: [['HV_Vs 표시 최대 오차', V(vs.hv, 'max_disp_err', 3), 'var(--warn-fg)'], ['표시 평균 |오차|', vs.hv?.avg_abs_disp_err !== undefined ? fmt(vs.hv.avg_abs_disp_err, 3) + ' V' : '—'],
            ['(참고) 출력 최대 오차', V(vs.hv, 'max_err', 3)], ['포인트', vs.hv ? vs.hv.n : '—']],
          CV_DAC: [['CV 최대 오차', V(vs.cv, 'max_err', 4), 'var(--warn-fg)'], ['CV 평균 |오차|', vs.cv ? fmt(vs.cv.avg_abs_err, 4) + ' V' : '—'],
            ['CV 최대 오차율', V(vs.cv, 'max_pct', 3, ' %')], ['포인트', vs.cv ? vs.cv.n : '—']],
        }[s.target]).map(([k, v, c]) => `<div><div class="k">${k}</div><div class="v" style="color:${c || 'var(--tx)'}">${v}</div></div>`).join('');
        const j = job();
        $('#vWhen').textContent = j?.kind === 'verify' && j.finished ? fmtDateTime(j.finished) : '';
        $('#jNow').innerHTML = s.verdict ? `<div class="banner ${s.verdict === 'pass' ? 'ok' : 'err'}">판정: <b>${s.verdict === 'pass' ? '합격' : '불합격'}</b>
          <span class="small">${esc(s.memo || '')}</span></div>` : '';
        ['jPass', 'jFail'].forEach(id => { $('#' + id).disabled = !can() || !pts.verify.length || jobActive(); });
        $('#vRun').disabled = $('#vRunStep').disabled = !can() || jobActive();
        $('#rGo').disabled = !can() || jobActive();
        if (!dirty && document.activeElement?.tagName !== 'INPUT') {
          const c = s.verify_cfg;
          for (const t of ['hv', 'cv']) { $(`#v${t}En`).checked = !!c[t].enabled; }
        }
        const P = pts.verify.filter(p => p.target === vt);
        $('#vCnt').textContent = `${vt.toUpperCase()} ${P.length} point`;
        const isVs = S().target === 'HV_VS';            // HV_ADC 검증만 HV_Vs · ADC raw 열 (HV_DAC 는 HV_Vs 를 읽지 않음)
        $('#vHead').innerHTML = vt === 'hv'
          ? '<tr><th class="n">#</th><th class="n">설정 (V)</th><th class="n">DMM (V)</th><th class="n">출력 오차 (V)</th><th class="n">오차 %</th>'
            + (isVs ? '<th class="n">HV_Vs (V)</th><th class="n">ADC raw</th><th class="n">표시 오차 (V)</th>' : '') + '</tr>'
          : '<tr><th class="n">#</th><th class="n">설정 (V)</th><th class="n">DMM (V)</th><th class="n">오차 (V)</th><th class="n">오차 %</th></tr>';
        const mx = P.reduce((m, p) => Math.max(m, Math.abs(p.err)), 0);
        $('#vRows').innerHTML = P.map((p, i) => {
          const hi = mx > 0 && Math.abs(p.err) >= mx * 0.7 && Math.abs(p.err) > (vt === 'hv' ? 0.05 : 0.002);
          return `<tr class="${hi ? 'sel' : ''}"><td class="n">${i + 1}</td><td class="n">${fmt(p.set ?? p.setv, vt === 'hv' ? 1 : 3)}</td><td class="n">${fmt(p.meas, 4)}</td>
            <td class="n" style="color:${hi ? 'var(--warn-fg)' : 'var(--tx)'}">${sgn(p.err, vt === 'hv' ? 3 : 4)}</td><td class="n">${p.pct === null || p.pct === undefined ? '—' : sgn(p.pct, 3)}</td>
            ${vt === 'hv' && isVs ? `<td class="n">${p.hv_vs === null || p.hv_vs === undefined ? '—' : fmt(p.hv_vs, 3)}</td>
              <td class="n">${p.raw === null || p.raw === undefined ? '—' : fmt(p.raw, 1)}</td>
              <td class="n" style="color:var(--info-fg)">${sgn(p.disp_err, 3)}</td>` : ''}</tr>`;
        }).join('') || `<tr><td colspan="8" class="mute">검증 결과 없음</td></tr>`;
        draw();
      },
    };

    function draw() {
      if (!$('#vChart')) return;
      const P = pts.verify.filter(p => p.target === vt);
      const x = (p) => p.set ?? p.setv;
      $('#vTitle').textContent = `${S().target_label} 검증 — 설정 V 대비 오차`;
      $('#vSub').textContent = vt === 'hv' ? '출력 오차 = DMM − 설정 · 표시 오차 = HV_Vs − DMM' : '오차 = DMM − 설정';
      const series = [{ points: P.map(p => [x(p), p.err]), color: '#E39A3B', dots: 3.5, label: vt === 'hv' ? 'HV_DAC 출력' : 'CV_DAC 출력' }];
      if (vt === 'hv') series.push({ points: P.filter(p => p.disp_err !== null && p.disp_err !== undefined).map(p => [x(p), p.disp_err]), color: '#6FA8DC', dots: 3, label: 'HV_ADC 표시' });
      xyChart($('#vChart'), { height: 300, series, ref: 'zero', symmetric: true, legend: true,
        xMin: vt === 'hv' ? 0 : -5, xMax: vt === 'hv' ? 200 : 5, xLabel: '설정 V', yLabel: '오차 V', emptyText: '검증 결과 없음' });
    }
  }

  // ══════════════════════════════════════════════════════════════════
  // ⑥ 장비 비교
  // ══════════════════════════════════════════════════════════════════
  function page6() {
    let rows = [], picked = [], type = 'CV_DAC', base = 'nominal', unit = 'V', data = null;
    const color = (id) => DEV_COLORS[picked.indexOf(id) % DEV_COLORS.length];
    return {
      build() {
        body().innerHTML = `
        <div class="calL" style="grid-template-columns:340px minmax(0,1fr) 0">
          <section class="panel col" style="gap:10px">
            <div class="row"><h2>보정 이력</h2><span class="small mute ml-auto" id="hN"></span></div>
            <div class="f2">
              <select id="hDev" aria-label="장비"><option value="">전체 장비</option>${Array.from({ length: 20 }, (_, i) => `<option value="${i + 1}">AOS ${id2(i + 1)}</option>`).join('')}</select>
              <input type="text" id="hSn" placeholder="SN" aria-label="SN">
            </div>
            <label class="row small" style="gap:8px;cursor:pointer"><input type="checkbox" id="hSaved" checked> F/W 에 저장한 세션만</label>
            <div class="row"><button class="btn sm" type="button" id="hSame">같은 SN 전부 (드리프트)</button><button class="btn sm ghost ml-auto" type="button" id="hClr">선택 해제</button></div>
            <div class="hlist" id="hList"></div>
          </section>
          <div class="col" style="gap:16px;min-width:0">
            <section class="panel col" style="gap:8px">
              <div class="row" style="gap:12px;flex-wrap:wrap">
                <div class="seg sm" id="cType">${TYPES.map(t => `<button type="button" data-v="${t}" class="${t === type ? 'on' : ''}">${TYPE_LABEL[t]}</button>`).join('')}</div>
                <span class="label">기준</span><select id="cBase"><option value="nominal">공칭 식</option></select>
                <div class="seg sm" id="cUnit"><button type="button" data-v="V" class="on">V</button><button type="button" data-v="%">%</button></div>
                <a class="btn sm ml-auto" id="cCsv" target="_blank" rel="noopener">CSV</a>
              </div>
              <div class="row"><h2 id="cTitle">—</h2><span class="small mute" id="cSub"></span></div>
              <canvas class="calcv" id="cChart" style="height:380px"></canvas>
            </section>
            <section class="panel">
              <div class="row" style="margin-bottom:8px"><h2>장비별 요약</h2><span class="small mute">1 차 근사 기울기 · 오프셋 (공칭 → 실측)</span></div>
              <div class="tbl-wrap"><table class="t fixed"><thead><tr><th></th><th>장비</th><th>SN</th><th>일시</th><th>테이블</th><th class="n">point</th>
                <th class="n">기울기</th><th class="n">오프셋</th><th class="n">최대 편차</th><th class="n">출력 시작</th><th class="n">검증 최대 오차</th><th>판정</th><th></th></tr></thead>
                <tbody id="cRows"></tbody></table></div>
            </section>
          </div>
          <div></div>
        </div>`;
        const reload = debounce(loadList, 300);
        ['#hDev', '#hSaved'].forEach(s => $(s).addEventListener('change', loadList));
        $('#hSn').addEventListener('input', reload);
        $('#hClr').addEventListener('click', () => { picked = []; renderList(); loadCmp(); });
        $('#hSame').addEventListener('click', () => {
          const sn = rows.find(r => r.id === picked[0])?.sn || $('#hSn').value.trim();
          if (!sn) { toast('SN 이 있는 세션을 하나 고르거나 SN 을 입력하세요', 'warn'); return; }
          picked = rows.filter(r => r.sn === sn).slice(0, 12).map(r => r.id); renderList(); loadCmp();
        });
        view.querySelectorAll('#cType button').forEach(b => b.addEventListener('click', () => {
          type = b.dataset.v; view.querySelectorAll('#cType button').forEach(x => x.classList.toggle('on', x === b)); loadCmp();
        }));
        view.querySelectorAll('#cUnit button').forEach(b => b.addEventListener('click', () => {
          unit = b.dataset.v; view.querySelectorAll('#cUnit button').forEach(x => x.classList.toggle('on', x === b)); loadCmp();
        }));
        $('#cBase').addEventListener('change', () => { base = $('#cBase').value; loadCmp(); });
        onResize($('#cChart'), draw);
        loadList();
      },
    };

    async function loadList() {
      try {
        const r2 = await get(`/api/cal/history${qs({ device_id: $('#hDev').value, sn: $('#hSn').value.trim(), saved_only: $('#hSaved').checked ? 'true' : '', limit: 200 })}`);
        rows = r2.rows;
        if (!picked.length) {                 // 처음: 고른 테이블을 저장한 세션, 장비별 최신 최대 4 개
          const seen = new Set();
          for (const r of rows) {
            if (r.target && r.target !== type) continue;
            if (!seen.has(r.device_id)) { seen.add(r.device_id); picked.push(r.id); }
            if (picked.length >= 4) break;
          }
        }
        renderList();
        loadCmp();
      } catch (e) { toast(errMsg(e), 'err'); }
    }

    function renderList() {
      $('#hN').textContent = `${rows.length} 건 · ${picked.length} 선택`;
      $('#hList').innerHTML = rows.map(r => {
        const on = picked.includes(r.id);
        return `<label class="${on ? 'on' : ''}"><input type="checkbox" data-id="${esc(r.id)}" ${on ? 'checked' : ''}>
          <span class="sw" style="background:${on ? color(r.id) : '#3C4551'}"></span>
          <div style="min-width:0"><div class="mono" style="font-weight:600">AOS ${id2(r.device_id)} <span class="chip ${r.target ? 'warn' : 'gray'}">${esc(TARGET_INFO[r.target]?.label || '여러 대상')}</span> <span class="small dim">${esc(r.sn || '')}</span></div>
            <div class="small mute">${fmtShort((r.created || 0) * 1000)} · ${r.mode === 'partial' ? '일부' : '전체'} · ${(r.saved_types || []).length ? (r.saved_types || []).join('·') : '저장 안 함'}</div></div>
          <span class="chip ml-auto ${r.verdict === 'pass' ? 'ok' : r.verdict === 'fail' ? 'err' : 'gray'}">${r.verdict === 'pass' ? '합격' : r.verdict === 'fail' ? '불합격' : '미판정'}</span></label>`;
      }).join('') || '<div class="small mute">기록 없음</div>';
      view.querySelectorAll('#hList input').forEach(c => c.addEventListener('change', () => {
        const id = c.dataset.id;
        picked = c.checked ? [...picked, id].slice(-12) : picked.filter(x => x !== id);
        renderList(); loadCmp();
      }));
      const b = $('#cBase');
      b.innerHTML = '<option value="nominal">공칭 식</option>' + picked.map(id => {
        const r = rows.find(x => x.id === id);
        return `<option value="${esc(id)}">기준 장비 AOS ${id2(r?.device_id || 0)} ${esc(r?.sn || '')} ${r ? fmtShort(r.created * 1000) : ''}</option>`;
      }).join('');
      if (!picked.includes(base)) base = 'nominal';
      b.value = base;
    }

    async function loadCmp() {
      if (!picked.length) { data = null; draw(); $('#cRows').innerHTML = ''; return; }
      const q = qs({ ids: picked.join(','), type, base, unit });
      $('#cCsv').href = csvUrl(`/api/cal/compare/export.csv${q}`);
      try { data = await get(`/api/cal/compare${q}`); } catch (e) { toast(errMsg(e), 'err'); data = null; }
      draw();
      $('#cRows').innerHTML = (data?.summary || []).map(sm => `<tr>
        <td><span class="sw" style="background:${color(sm.id)};display:inline-block;width:12px;height:3px"></span></td>
        <td class="mono">AOS ${id2(sm.device_id)}</td><td class="mono">${esc(sm.sn || '—')}</td><td class="n">${fmtShort((sm.created || 0) * 1000)}</td>
        <td>${sm.stage === 'saved' ? '저장' : sm.stage === 'new' ? '측정만' : sm.stage === 'backup' ? '백업(유지)' : '—'}</td><td class="n">${sm.no}</td>
        <td class="n">${sm.slope === null ? '—' : fmt(sm.slope, 5)}</td><td class="n">${sm.offset === null ? '—' : sgn(sm.offset, 3)}</td>
        <td class="n" style="color:var(--info-fg)">${sm.max_dev === null ? '—' : sgn(sm.max_dev, 3) + (unit === '%' ? ' %' : '')}</td>
        <td class="n">${sm.start_v === null || sm.start_v === undefined ? '—' : fmt(sm.start_v, 1)}</td>
        <td class="n">${sm.verify_max_err === null || sm.verify_max_err === undefined ? '—' : sgn(sm.verify_max_err, 3)}</td>
        <td><span class="chip ${sm.verdict === 'pass' ? 'ok' : sm.verdict === 'fail' ? 'err' : 'gray'}">${sm.verdict === 'pass' ? '합격' : sm.verdict === 'fail' ? '불합격' : '미판정'}</span></td>
        <td><a class="small" href="${csvUrl(`/api/cal/history/${sm.id}/export.csv`)}" target="_blank" rel="noopener">CSV</a></td></tr>`).join('');
    }

    function draw() {
      if (!$('#cChart')) return;
      $('#cTitle').textContent = `${TYPE_LABEL[type]} — ${base === 'nominal' ? '공칭' : '기준 장비'} 대비 편차`;
      $('#cSub').textContent = type === 'HV_VS' ? 'x 공칭 V (raw × 200 / FS) · y 표시 − 기준' : 'x DAC 의 공칭 V · y 실측 − 기준';
      const series = (data?.series || []).map(sr => ({
        points: sr.points.filter(p => p.dev !== null).map(p => [p.nom, p.dev]), color: color(sr.id), width: 2,
        label: `AOS ${id2(sr.device_id)}${sr.sn ? ' ' + sr.sn : ''} ${fmtShort((sr.created || 0) * 1000)}`,
      }));
      xyChart($('#cChart'), { height: 380, series, ref: 'zero', legend: true, xLabel: '공칭 V', yLabel: `편차 ${unit}`,
        xMin: type === 'CV_DAC' ? -5 : 0, xMax: type === 'CV_DAC' ? 5 : 200, emptyText: '왼쪽에서 세션을 고르세요' });
    }
  }

  // ── 시작 ─────────────────────────────────────────────────────────
  await poll(true);
  if (!ui.built) build();
  renderBar();
  refresh();
  loop();

  return {
    cleanup() { alive = false; clearTimeout(timer); cleanups.forEach(f => { try { f(); } catch { /* */ } }); },
    update(r2) {
      if (r2.name !== 'cal') return false;
      const n = stepOf(r2);
      if (n !== step) { step = n; build(); renderBar(); refresh(); }
      return true;
    },
  };
}

function stepOf(r) {
  const n = parseInt(r.args?.[0], 10);
  return n >= 1 && n <= 6 ? n : 1;
}
