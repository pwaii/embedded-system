import React, { useEffect, useRef, useState } from 'react';
import { Chart, registerables } from 'chart.js';
import { connectDemo } from './demo.js';
import { connectFirebase } from './firebase.js';
import { connectSerial } from './serial.js';
import { DEFAULT_CONFIG, formatTime, playerName, statsForGame, timerTone, validateConfig } from './game.js';

Chart.register(...registerables);

const stateLabels = { SETUP: 'รอการตั้งค่า', READY: 'พร้อมเริ่มเกม', RUN: 'กำลังเล่น', PAUSE: 'หยุดชั่วคราว', OVER: 'จบเกมแล้ว' };
const tabs = [['live', 'Game'], ['stats', 'Stats'], ['credits', 'Credits']];

function ChartView({ type, labels, datasets }) {
  const canvas = useRef(null);
  const chartData = JSON.stringify({ labels, datasets });
  useEffect(() => {
    const data = JSON.parse(chartData);
    const palette = getComputedStyle(document.documentElement);
    const resolveColor = (color) => Array.isArray(color) ? color.map(resolveColor) : color?.startsWith('--') ? palette.getPropertyValue(color).trim() : color;
    data.datasets.forEach((dataset) => {
      dataset.backgroundColor = resolveColor(dataset.backgroundColor);
      dataset.borderColor = resolveColor(dataset.borderColor);
    });
    const chart = new Chart(canvas.current, {
      type,
      data,
      options: {
        responsive: true, maintainAspectRatio: false,
        color: palette.getPropertyValue('--color-ink').trim(),
        plugins: { legend: { display: data.datasets.length > 1, position: 'bottom', labels: { color: palette.getPropertyValue('--color-ink').trim() } } },
        scales: { y: { beginAtZero: true, title: { display: true, text: 'วินาที' }, ticks: { color: palette.getPropertyValue('--color-ink').trim() }, grid: { color: palette.getPropertyValue('--color-blue').trim() } }, x: { ticks: { color: palette.getPropertyValue('--color-ink').trim() }, grid: { display: false } } },
      },
    });
    return () => chart.destroy();
  }, [type, chartData]);
  return <div className="chart"><canvas ref={canvas} role="img" aria-label={type === 'bar' ? 'กราฟเวลาเฉลี่ยต่อเทิร์น' : 'กราฟระยะเวลาแต่ละเทิร์น'} /></div>;
}

function App() {
  const [mode, setMode] = useState('firebase');
  const [tab, setTab] = useState('live');
  const [data, setData] = useState({ status: null, config: null, games: {}, connected: false, offset: 0, command: null });
  const [receivedAt, setReceivedAt] = useState(0);
  const [clock, setClock] = useState(() => ({ wall: Date.now(), mono: performance.now() }));
  const [error, setError] = useState('');
  const [notice, setNotice] = useState('');
  const [busy, setBusy] = useState(false);
  const [selectedGame, setSelectedGame] = useState('');
  const connection = useRef(null);
  const session = useRef(null);

  useEffect(() => {
    const currentSession = { active: true };
    session.current = currentSession;
    let client;
    setData({ status: null, config: null, games: {}, connected: false, offset: 0, command: null });
    setError('');
    setNotice('');
    setSelectedGame('');
    const onData = (key, value) => {
      if (!currentSession.active) return;
      if (key === 'status') setReceivedAt(performance.now());
      setData((old) => ({ ...old, [key]: value }));
    };
    const onError = (err) => { if (currentSession.active) setError(`การเชื่อมต่อ: ${err.message}`); };
    currentSession.onData = onData;
    currentSession.onError = onError;
    async function connect() {
      try {
        if (mode === 'usb') return;
        client = mode === 'demo' ? connectDemo(onData) : await connectFirebase(onData, onError);
        if (currentSession.active) connection.current = client;
        else client.close();
      } catch (err) { onError(err); }
    }
    connect();
    return () => {
      currentSession.active = false;
      const current = connection.current;
      connection.current = null;
      if (current) Promise.resolve(current.close()).catch((err) => console.error('ปิดการเชื่อมต่อไม่สำเร็จ:', err));
    };
  }, [mode]);

  useEffect(() => {
    const interval = setInterval(() => setClock({ wall: Date.now(), mono: performance.now() }), 100);
    return () => clearInterval(interval);
  }, []);

  const status = data.status;
  const online = Boolean(data.connected && status && typeof status.updated_at === 'number' && clock.wall + (data.offset || 0) - status.updated_at <= 5000);
  const remaining = status ? status.remaining_ms - (status.state === 'RUN' && online ? Math.max(0, clock.mono - receivedAt) : 0) : 0;
  const tone = status ? timerTone(status.state, remaining, status.limit_s) : 'good';
  const config = data.config || DEFAULT_CONFIG;
  const names = status?.game_id && data.games?.[status.game_id]?.meta?.names || config.names;
  const games = Object.entries(data.games || {}).filter(([, game]) => game?.meta).sort((a, b) => (b[1].meta.started_at || 0) - (a[1].meta.started_at || 0));
  const activeGameId = games.some(([id]) => id === selectedGame) ? selectedGame : (status?.game_id && data.games?.[status.game_id]?.meta ? status.game_id : games[0]?.[0]);
  const activeGame = data.games?.[activeGameId];

  async function connectBoard() {
    const currentSession = session.current;
    setError(''); setNotice('');
    if (!navigator.serial) {
      setError('เบราว์เซอร์นี้ไม่รองรับ Web Serial ใช้ Chrome หรือ Edge บนคอมพิวเตอร์ผ่าน localhost หรือ HTTPS');
      return;
    }
    setBusy(true);
    try {
      const port = await navigator.serial.requestPort();
      if (!currentSession.active) return;
      setData((old) => ({ ...old, status: null, games: {} }));
      const client = await connectSerial(port, currentSession.onData, currentSession.onError);
      if (!currentSession.active) await client.close();
      else {
        connection.current = client;
        setNotice('เปิดพอร์ตแล้ว รอข้อความ STATE จากบอร์ด');
      }
    } catch (err) {
      if (currentSession.active) setError(`เชื่อมต่อ USB ไม่สำเร็จ: ${err.message}`);
    } finally { if (currentSession.active) setBusy(false); }
  }
  async function disconnectBoard() {
    const client = connection.current;
    connection.current = null;
    setBusy(true); setError('');
    try {
      if (client) await client.close();
      setNotice('ตัดการเชื่อมต่อ USB แล้ว');
    } catch (err) { setError(`ปิดพอร์ต USB ไม่สำเร็จ: ${err.message}`); }
    finally { setBusy(false); }
  }

  async function perform(action, message) {
    setError(''); setNotice(''); setBusy(true);
    try {
      if (!connection.current) throw new Error('ยังไม่ได้เชื่อมต่อ');
      await action(connection.current);
      setNotice(message);
    } catch (err) { setError(err.message); }
    finally { setBusy(false); }
  }
  function send(cmd) {
    if (cmd === 'RESET' && !window.confirm('รีเซ็ตเกมปัจจุบันหรือไม่?')) return;
    if (cmd === 'END' && !window.confirm('จบเกมปัจจุบันหรือไม่?')) return;
    perform((client) => client.command(cmd), mode === 'demo' ? 'อัปเดตเครื่องจำลองแล้ว' : 'ส่งคำสั่งแล้ว รอเครื่องอัปเดตสถานะ');
  }
  const canControl = mode !== 'usb' && online && !busy && (mode === 'demo' || !data.command);

  return (
    <div className="app-shell">
      <aside className="sidebar">
        <a className="brand" href="#live" onClick={(event) => { event.preventDefault(); setTab('live'); }}><span>turntable<small>BOARD GAME TIMER</small></span></a>
        <nav aria-label="เมนูหลัก">{tabs.map(([id, label]) => <button key={id} className={`nav-item ${tab === id ? 'active' : ''}`} aria-current={tab === id ? 'page' : undefined} onClick={() => setTab(id)}>{label}</button>)}</nav>
      </aside>
      <main>
        <header className="topbar"><div className="top-title">Board Game Turn Timer</div><div className="top-actions"><label className="mode-label">โหมด <select value={mode} onChange={(event) => setMode(event.target.value)}><option value="firebase">ปกติ · Firebase</option><option value="demo">ทดลอง · เมาส์</option><option value="usb">บอร์ดจริง · USB อ่านอย่างเดียว</option></select></label><span className={`connection ${online ? 'is-online' : ''}`}>{online ? 'เครื่องออนไลน์' : 'เครื่องออฟไลน์'}</span></div></header>
        <div className="content">
          {mode === 'demo' && <div className="demo-banner"><strong>โหมดทดลอง</strong> · ใช้เครื่องจำลองในเบราว์เซอร์ ข้อมูลจะหายเมื่อรีเฟรช และไม่ส่งไปยังบอร์ดหรือ Firebase</div>}
          {mode === 'firebase' && <div className="cloud-banner">Firebase mode · คำสั่งจะส่งไปยังเครื่องผ่าน Firebase และ ESP32</div>}
          {mode === 'usb' && <div className="cloud-banner">โหมดบอร์ดจริง · รับข้อมูลผ่าน USB เท่านั้น ไม่ส่งคำสั่งหรือค่าตั้งกลับบอร์ด และไม่ใช้ Firebase ข้อมูลจะหายเมื่อรีเฟรช<br />{data.connected ? <button className="button secondary" disabled={busy} onClick={disconnectBoard}>ตัดการเชื่อมต่อ USB</button> : <button className="button secondary" disabled={busy} onClick={connectBoard}>เชื่อมต่อบอร์ดผ่าน USB</button>}</div>}
          {error && <div className="alert error" role="alert">{error}<button onClick={() => setError('')} aria-label="ปิด">×</button></div>}
          {notice && <div className="alert notice" role="status">{notice}<button onClick={() => setNotice('')} aria-label="ปิด">×</button></div>}
          {tab === 'live' && <>
            <Live status={status} online={online} remaining={remaining} tone={tone} names={names} canControl={canControl} send={send} mode={mode} pending={!!data.command} />
            <section id="game-setup" className="game-setup" aria-label="ตั้งค่าเกม">
              {mode === 'usb' ? <BoardSetup status={status} /> : <Setup key={`${mode}-${JSON.stringify(data.config)}`} config={config} status={status} online={online} busy={busy} save={(value) => perform((client) => client.saveConfig(value), mode === 'demo' ? 'บันทึกการตั้งค่าในเครื่องจำลองแล้ว' : 'บันทึกลง Firebase แล้ว รอเครื่องรับการตั้งค่า')} />}
            </section>
          </>}
          {tab === 'stats' && <Stats games={games} activeGame={activeGame} activeGameId={activeGameId} setSelectedGame={setSelectedGame} now={clock.wall + (data.offset || 0)} />}
          {tab === 'credits' && <Credits />}
        </div>
      </main>
    </div>
  );
}

function PageHeading({ kicker, title, description, right }) {
  return <div className="page-heading"><div><div className="eyebrow">{kicker}</div><h1>{title}</h1><p>{description}</p></div>{right}</div>;
}

function Live({ status, online, remaining, tone, names, canControl, send, mode, pending }) {
  const playing = status && ['RUN', 'PAUSE'].includes(status.state);
  const progress = status ? Math.max(0, Math.min(1, remaining / (status.limit_s * 1000))) : 0;
  const next = playing ? status.player % status.players + 1 : 0;
  return <>
    <PageHeading kicker="LIVE GAME" title="Game on" description="ดูเวลาและตั้งค่าเกมได้ในหน้าเดียว" />
    <div className="live-grid">
      <section className="timer-card">
        <div className="card-top"><span className="label">CURRENT TURN</span><span className="status-pill"><i />{status ? stateLabels[status.state] : 'รอข้อมูล'}</span></div>
        <div className="timer-content">
          <div className={`timer-ring ${tone}`} style={{ '--progress': `${remaining < 0 ? 100 : progress * 100}%` }}>
            <div className="timer-inner">
              <span className="timer-label">{remaining < 0 ? 'เวลาเกิน' : 'เวลาคงเหลือ'}</span>
              <strong>{status ? formatTime(remaining) : '--:--'}</strong>
              <span className="timer-sub">{status ? `${status.limit_s} วินาที / เทิร์น` : 'รอข้อมูลจากเครื่อง'}</span>
              {status && <span className="timer-percent">{remaining < 0 ? 'เกินเวลาที่กำหนด' : `เหลือ ${Math.ceil(progress * 100)}%`}</span>}
            </div>
          </div>
          <div className="turn-info"><div className="eyebrow">IT'S YOUR TURN</div><h2>{playing ? playerName(names, status.player) : 'พร้อมเมื่อคุณพร้อม'}</h2><p>{playing ? `ผู้เล่น ${status.player} จาก ${status.players} คน` : 'ตั้งค่าโต๊ะ แล้วเริ่มเกมกันเลย'}</p><div className="turn-divider" /><div className="next-label">UP NEXT</div><div className="next-name">{next ? playerName(names, next) : '—'}</div><div className="turn-number">TURN {String(status?.turn_no || 0).padStart(2, '0')}</div></div>
        </div>
        {status && remaining >= 0 && <p className="timer-legend">สีพาสเทล = เวลาคงเหลือ · สีเข้ม = เวลาที่ใช้ไป</p>}
        {!online && <p className="offline-note">เครื่องออฟไลน์หรือยังไม่มีข้อมูล เวลาที่แสดงอาจไม่ล่าสุด</p>}
        {pending && mode === 'firebase' && <p className="offline-note">มีคำสั่งรอเครื่องรับอยู่ กรุณารอสถานะอัปเดต</p>}
        {mode !== 'usb' && <div className="controls">
          {status && ['SETUP', 'READY'].includes(status.state) && <button className="button primary" disabled={!canControl} onClick={() => send('START')}>▶ &nbsp; เริ่มเกม</button>}
          {status?.state === 'RUN' && <button className="button primary" disabled={!canControl} onClick={() => send('PAUSE')}>Ⅱ &nbsp; หยุดชั่วคราว</button>}
          {status?.state === 'PAUSE' && <button className="button primary" disabled={!canControl} onClick={() => send('RESUME')}>▶ &nbsp; เล่นต่อ</button>}
          {playing && mode === 'demo' && <button className="button secondary" disabled={!canControl || status.state !== 'RUN'} onClick={() => send('NEXT')}>จบเทิร์น →</button>}
          {playing && <button className="button secondary" disabled={!canControl} onClick={() => send('END')}>จบเกม</button>}
          <button className="button ghost" disabled={!canControl} onClick={() => send('RESET')}>↻ &nbsp; รีเซ็ต</button>
        </div>}
        {mode === 'usb' && <p className="control-hint">ตั้งค่า เริ่ม หยุด และจบเทิร์นด้วยปุ่มหรือ encoder บนบอร์ดเท่านั้น</p>}
        {mode === 'firebase' && <p className="control-hint">จบเทิร์นด้วยปุ่มบนเครื่อง · คำสั่งเว็บไม่ยืนยันว่าเครื่องรับหรือทำสำเร็จจนกว่าสถานะจะเปลี่ยน</p>}
      </section>
      <section className="mini-card players-card"><div className="card-top"><span className="label">AROUND THE TABLE</span></div><h3>Players <span>{status?.players || '—'}</span></h3><div className="player-list">{status ? Array.from({ length: status.players }, (_, i) => <div className="player-row" key={i}><span className={`avatar avatar-${i % 4}`}>{String(i + 1).padStart(2, '0')}</span><span>{playerName(names, i + 1)}</span>{playing && status.player === i + 1 && <span className="playing-tag">PLAYING</span>}</div>) : <p className="muted">รอข้อมูลจากเครื่อง</p>}</div><a className="text-button" href="#game-setup">{mode === 'usb' ? 'ดูค่าจากบอร์ด' : 'ตั้งค่าเกม'} ↓</a></section>
    </div>
  </>;
}

function BoardSetup({ status }) {
  return <>
    <h2 className="setup-heading">ค่าจากบอร์ด</h2>
    <section className="panel setup-form">
      <div className="section-title"><span className="section-number">01</span><div><h3>ค่าปัจจุบันจากบอร์ด</h3><p>ปรับด้วย rotary encoder ที่เครื่อง</p></div></div>
      <div className="field-grid"><div>จำนวนผู้เล่น <strong>{status ? `${status.players} คน` : '—'}</strong></div><div>เวลาต่อเทิร์น <strong>{status ? `${status.limit_s} วินาที` : '—'}</strong></div></div>
      <p className="offline-note">ชื่อไม่ได้ส่งมาจาก STM32 ตาม protocol จึงแสดง Player 1, Player 2 ... ในโหมด USB</p>
    </section>
  </>;
}

function Setup({ config, status, online, busy, save }) {
  const [players, setPlayers] = useState(config.players);
  const [limit, setLimit] = useState(config.limit_s);
  const [names, setNames] = useState(() => ({ ...config.names }));
  const [validation, setValidation] = useState('');
  const locked = !online || !status || ['RUN', 'PAUSE'].includes(status.state);
  function submit(event) {
    event.preventDefault();
    const cleaned = Object.fromEntries(Array.from({ length: players }, (_, i) => [i + 1, (names[i + 1] || '').trim()]));
    const value = { players: Number(players), limit_s: Number(limit), names: cleaned };
    const message = validateConfig(value);
    setValidation(message);
    if (!message) save(value);
  }
  return <>
    <h2 className="setup-heading">ตั้งค่าเกม</h2>
    <form className="panel setup-form" onSubmit={submit}>
      <div className="section-title"><span className="section-number">01</span><div><h3>Game settings</h3><p>เริ่มต้นด้วยกติกาของโต๊ะคุณ</p></div></div>
      <div className="field-grid"><label>จำนวนผู้เล่น<select value={players} onChange={(e) => setPlayers(Number(e.target.value))}>{[2, 3, 4, 5, 6].map((n) => <option key={n} value={n}>{n} คน</option>)}</select></label><label>เวลาต่อเทิร์น (วินาที)<input type="number" min="10" max="300" step="5" required value={limit} onChange={(e) => setLimit(e.target.value)} /><small>10–300 วินาที เพิ่มทีละ 5 วินาที</small></label></div>
      <div className="section-title names-title"><span className="section-number">02</span><div><h3>Meet the players</h3><p>ใส่ชื่อให้ทุกคนในวง</p></div></div>
      <div className="name-grid">{Array.from({ length: players }, (_, i) => <label key={i}>ผู้เล่น {i + 1}<input required maxLength={16} placeholder={`Player ${i + 1}`} value={names[i + 1] || ''} onChange={(e) => setNames({ ...names, [i + 1]: e.target.value })} /></label>)}</div>
      {validation && <p className="field-error" role="alert">{validation}</p>}
      {locked && <p className="offline-note">ต้องมีเครื่องออนไลน์และไม่อยู่ระหว่างเกมก่อนบันทึกการตั้งค่า</p>}
      <button className="button primary save-button" disabled={locked || busy}>บันทึกการตั้งค่า &nbsp; ↗</button>
    </form>
  </>;
}

function Stats({ games, activeGame, activeGameId, setSelectedGame, now }) {
  const stats = statsForGame(activeGame);
  const turns = Object.values(activeGame?.turns || {}).filter(Boolean).sort((a, b) => a.turn_no - b.turn_no);
  const played = stats.filter((item) => item.count);
  const slowest = turns.reduce((a, b) => !a || b.duration_ms > a.duration_ms ? b : a, null);
  const colors = ['--color-pink', '--color-blue', '--color-yellow', '--color-green', '--color-lavender', '--color-ink'];
  const labels = stats.map((item) => item.name);
  const barData = [{ label: 'เวลาเฉลี่ย', data: stats.map((item) => item.mean === null ? null : item.mean / 1000), backgroundColor: colors, borderRadius: 6 }];
  const lineData = stats.map((item, index) => ({ label: item.name, data: turns.map((turn) => turn.player === item.player ? turn.duration_ms / 1000 : null), borderColor: colors[index], backgroundColor: colors[index], spanGaps: true, tension: 0.25, pointRadius: 4 }));
  return <>
    <PageHeading kicker="GAME STATS" title="The story so far" description="เรื่องราวของแต่ละเทิร์น ในตัวเลข" right={games.length > 0 && <label className="game-select">เลือกเกม <select value={activeGameId || ''} onChange={(e) => setSelectedGame(e.target.value)}>{games.map(([id, game]) => <option key={id} value={id}>{game.meta.started_at ? new Date(game.meta.started_at).toLocaleString('th-TH') : 'ไม่ทราบเวลา'} · {id}</option>)}</select></label>} />
    {!activeGame ? <div className="panel empty"><h3>ยังไม่มีประวัติเกม</h3><p>เริ่มเกมและจบเทิร์นแรกเพื่อดูสถิติที่นี่</p></div> : <>
      {activeGame.meta.partial && <div className="alert notice">เชื่อมต่อหลังเกมเริ่มแล้ว: แสดงเฉพาะเทิร์นที่ได้รับหลังเชื่อมต่อ ประวัติอาจไม่ครบ</div>}
      <div className="summary-grid"><div className="summary-card"><span>GAME STATUS</span><strong>{activeGame.meta.ended_at ? 'จบแล้ว' : activeGame.meta.started_at && now - activeGame.meta.started_at > 3600000 ? 'ไม่สมบูรณ์' : 'กำลังเล่น'}</strong><small>#{activeGameId}</small></div><div className="summary-card"><span>TOTAL TURNS</span><strong>{turns.length}</strong><small>เทิร์นที่บันทึกแล้ว</small></div><div className="summary-card"><span>LONGEST TURN</span><strong>{slowest ? formatTime(slowest.duration_ms) : '—'}</strong><small>{slowest ? playerName(activeGame.meta.names, slowest.player) : 'ยังไม่มีข้อมูล'}</small></div><div className="summary-card accent"><span>TABLE MVP</span><strong>{played.length ? [...played].sort((a, b) => a.mean - b.mean)[0].name : '—'}</strong><small>สายฟ้าแลบ · เฉลี่ยเร็วสุด</small></div></div>
      {turns.length ? <><div className="chart-grid"><section className="panel"><div className="chart-heading"><div><span className="label">PLAYER COMPARISON</span><h3>เวลาเฉลี่ยต่อเทิร์น</h3></div></div><ChartView type="bar" labels={labels} datasets={barData} /></section><section className="panel"><div className="chart-heading"><div><span className="label">TURN BY TURN</span><h3>ระยะเวลาแต่ละเทิร์น</h3></div></div><ChartView type="line" labels={turns.map((turn) => `T${turn.turn_no}`)} datasets={lineData} /></section></div>
      <section className="panel table-panel"><div className="chart-heading"><div><span className="label">THE BREAKDOWN</span><h3>สถิติรายผู้เล่น</h3></div></div><div className="table-scroll"><table><thead><tr><th>ผู้เล่น</th><th>เทิร์น</th><th>เฉลี่ย</th><th>มัธยฐาน</th><th>นานสุด</th><th>เกินเวลา</th><th>เวลาเกินรวม</th></tr></thead><tbody>{stats.map((s) => <tr key={s.player}><td>{s.name}</td><td>{s.count}</td><td>{s.mean === null ? '—' : `${(s.mean / 1000).toFixed(1)} s`}</td><td>{s.median === null ? '—' : `${(s.median / 1000).toFixed(1)} s`}</td><td>{s.max === null ? '—' : `${(s.max / 1000).toFixed(1)} s`}</td><td>{s.overtimeCount} ({Math.round(s.overtimeRate * 100)}%)</td><td>{(s.totalOvertime / 1000).toFixed(1)} s</td></tr>)}</tbody></table></div>{played.length > 0 && <p className="stats-note">นักคิดแห่งโต๊ะ: {[...played].sort((a, b) => b.mean - a.mean)[0].name} · สายฟ้าแลบ: {[...played].sort((a, b) => a.mean - b.mean)[0].name}</p>}</section></> : <div className="panel empty"><h3>ยังไม่มีเทิร์นที่บันทึก</h3><p>เมื่อจบเทิร์นแล้ว สถิติจะแสดงที่นี่</p></div>}
    </>}
  </>;
}

function Credits() {
  const members = [
    ['Chiikawa - Sornchon Srichoonim (Boeing)', 'System Architect & Team Lead', 'สถาปัตยกรรม ระบบรวม และการทดสอบ', 'ChiikawaModerDesign.webp', 'Chiikawa'],
    ['Usagi - Pacharakamon Wattanasiri (Ice)', 'Embedded Developer', 'STM32 และการทำงานของเครื่อง', 'UsagiModernDesign.webp', 'Usagi'],
    ['Rakku - Rahut Nopnirapath (Ooh)', 'UI/UX & Web', 'ออกแบบและพัฒนาเว็บแดชบอร์ด', 'RakkoModernDesign.webp', 'Rakko'],
    ['Furuhonya - Pinnaraya Kantakanith (Pinn)', 'Connectivity & Cloud', 'ESP32 การเชื่อมต่อ และ Firebase', 'FuruhonyaModernDesign.webp', 'Furuhonya'],
  ];
  return <>
    <PageHeading kicker="OUR TEAM" title="Credits" description="ทีมผู้พัฒนา Board Game Turn Timer" />
    <ul className="credits-list">{members.map(([name, role, work, image, character]) => <li className="panel credit-card" key={name}>
      <img className="credit-image" src={`${import.meta.env.BASE_URL}images/${image}`} alt={`ตัวละคร ${character}`} />
      <div><span className="label">{role}</span><h2>{name}</h2><p>{work}</p></div>
    </li>)}</ul>
  </>;
}

export default App;
