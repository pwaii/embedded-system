import React, { useEffect, useRef, useState } from 'react';
import { Chart, registerables } from 'chart.js';
import { connectDemo } from './demo.js';
import { connectFirebase } from './firebase.js';
import { connectSerial } from './serial.js';
import { DEFAULT_CONFIG, formatTime, playerName, statsForGame, timerTone, validateConfig } from './game.js';

Chart.register(...registerables);

const stateLabels = { SETUP: 'Awaiting setup', READY: 'Ready to start', RUN: 'Playing', PAUSE: 'Paused', OVER: 'Game over' };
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
        scales: { y: { beginAtZero: true, title: { display: true, text: 'Seconds' }, ticks: { color: palette.getPropertyValue('--color-ink').trim() }, grid: { color: palette.getPropertyValue('--color-blue').trim() } }, x: { ticks: { color: palette.getPropertyValue('--color-ink').trim() }, grid: { display: false } } },
      },
    });
    return () => chart.destroy();
  }, [type, chartData]);
  return <div className="chart"><canvas ref={canvas} role="img" aria-label={type === 'bar' ? 'Average time per turn chart' : 'Turn duration chart'} /></div>;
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
  const [awaitingNext, setAwaitingNext] = useState(null);
  const [awaitingConfig, setAwaitingConfig] = useState(null);
  const [selectedGame, setSelectedGame] = useState('');
  const connection = useRef(null);
  const session = useRef(null);

  useEffect(() => {
    const currentSession = { active: true };
    session.current = currentSession;
    let client;
    setData({ status: null, config: null, games: {}, connected: false, offset: 0, command: null });
    setAwaitingNext(null);
    setAwaitingConfig(null);
    setError('');
    setNotice('');
    setSelectedGame('');
    const onData = (key, value) => {
      if (!currentSession.active) return;
      if (key === 'status') setReceivedAt(performance.now());
      setData((old) => ({ ...old, [key]: value }));
    };
    const onError = (err) => { if (currentSession.active) setError(`Connection: ${err.message}`); };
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
      if (current) Promise.resolve(current.close()).catch((err) => console.error('Failed to close the connection:', err));
    };
  }, [mode]);

  useEffect(() => {
    const interval = setInterval(() => setClock({ wall: Date.now(), mono: performance.now() }), 100);
    return () => clearInterval(interval);
  }, []);

  const status = data.status;
  useEffect(() => {
    if (!awaitingNext) return;
    if (status?.game_id !== awaitingNext.gameId || status?.turn_no !== awaitingNext.turn || status?.state !== 'RUN') {
      setAwaitingNext(null);
      return;
    }
    const timer = setTimeout(() => {
      setAwaitingNext(null);
      setError('The turn has not changed. Check the device status before sending the command again.');
    }, 8000);
    return () => clearTimeout(timer);
  }, [awaitingNext, status?.game_id, status?.turn_no, status?.state]);
  useEffect(() => {
    if (!awaitingConfig) return;
    if (status?.state === 'READY' && status.players === awaitingConfig.players && status.limit_s === awaitingConfig.limit_s) {
      setAwaitingConfig(null);
      return;
    }
    const timer = setTimeout(() => {
      setAwaitingConfig(null);
      setError('The device has not confirmed the settings. Check the device settings before starting the game.');
    }, 8000);
    return () => clearTimeout(timer);
  }, [awaitingConfig, status?.state, status?.players, status?.limit_s]);
  const online = Boolean(data.connected && status && typeof status.updated_at === 'number' && clock.wall + (data.offset || 0) - status.updated_at <= 5000);
  const remaining = status ? status.remaining_ms - (status.state === 'RUN' && online ? Math.max(0, clock.mono - receivedAt) : 0) : 0;
  const tone = status ? timerTone(status.state, remaining, status.limit_s) : 'good';
  const config = data.config || DEFAULT_CONFIG;
  const names = status?.game_id && data.games?.[status.game_id]?.meta?.names || (mode !== 'usb' ? config.names : null);
  const games = Object.entries(data.games || {}).filter(([, game]) => game?.meta).sort((a, b) => (b[1].meta.started_at || 0) - (a[1].meta.started_at || 0));
  const activeGameId = games.some(([id]) => id === selectedGame) ? selectedGame : (status?.game_id && data.games?.[status.game_id]?.meta ? status.game_id : games[0]?.[0]);
  const activeGame = data.games?.[activeGameId];

  async function connectBoard() {
    const currentSession = session.current;
    setError(''); setNotice('');
    if (!navigator.serial) {
      setError('This browser does not support Web Serial. Use Chrome or Edge on a computer via localhost or HTTPS.');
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
        setNotice('Port opened. Waiting for a STATE message from the board.');
      }
    } catch (err) {
      if (currentSession.active) setError(`USB connection failed: ${err.message}`);
    } finally { if (currentSession.active) setBusy(false); }
  }
  async function disconnectBoard() {
    const client = connection.current;
    connection.current = null;
    setBusy(true); setError('');
    try {
      if (client) await client.close();
      setNotice('USB disconnected.');
    } catch (err) { setError(`Failed to close the USB port: ${err.message}`); }
    finally { setBusy(false); }
  }

  async function perform(action, message) {
    setError(''); setNotice(''); setBusy(true);
    try {
      if (!connection.current) throw new Error('Not connected.');
      await action(connection.current);
      setNotice(message);
      return true;
    } catch (err) { setError(err.message); return false; }
    finally { setBusy(false); }
  }
  async function send(cmd) {
    if (cmd === 'RESET' && !window.confirm('Reset the current game?')) return;
    if (cmd === 'END' && !window.confirm('End the current game?')) return;
    if (cmd === 'NEXT' && mode === 'firebase') setAwaitingNext({ gameId: status.game_id, turn: status.turn_no });
    const sent = await perform((client) => client.command(cmd), mode === 'demo' ? 'Simulator updated.' : 'Command sent to Firebase. Waiting for the device to update its status.');
    if (!sent && cmd === 'NEXT') setAwaitingNext(null);
  }
  async function saveConfig(value) {
    if (mode === 'firebase' && (status?.state !== 'READY' || status.players !== value.players || status.limit_s !== value.limit_s)) {
      setAwaitingConfig({ players: value.players, limit_s: value.limit_s });
    }
    const saved = await perform((client) => client.saveConfig(value), mode === 'demo' ? 'Settings saved in the simulator.' : 'Settings saved to Firebase. Waiting for the device to receive them.');
    if (!saved) setAwaitingConfig(null);
  }
  const canControl = mode !== 'usb' && online && !busy && (mode === 'demo' || (!data.command && !awaitingNext && !awaitingConfig));

  return (
    <div className="app-shell">
      <aside className="sidebar">
        <a className="brand" href="#live" onClick={(event) => { event.preventDefault(); setTab('live'); }}><span>turntable<small>BOARD GAME TIMER</small></span></a>
        <nav aria-label="Main menu">{tabs.map(([id, label]) => <button key={id} className={`nav-item ${tab === id ? 'active' : ''}`} aria-current={tab === id ? 'page' : undefined} onClick={() => setTab(id)}>{label}</button>)}</nav>
      </aside>
      <main>
        <header className="topbar"><div className="top-title">Board Game Turn Timer</div><div className="top-actions"><label className="mode-label">Mode <select value={mode} onChange={(event) => setMode(event.target.value)}><option value="firebase">Normal · Firebase</option><option value="demo">Demo · Mouse</option><option value="usb">Board · USB read-only</option></select></label><span className={`connection ${online ? 'is-online' : ''}`}>{online ? 'Device online' : 'Device offline'}</span></div></header>
        <div className="content">
          {mode === 'demo' && <div className="demo-banner"><strong>Demo mode</strong> · Uses a browser simulator. Data is lost on refresh and is not sent to the board or Firebase.</div>}
          {mode === 'firebase' && <div className="cloud-banner">Firebase mode · Control from the web or device. Commands go through Firebase and ESP32; check the device status after sending.</div>}
          {mode === 'usb' && <div className="cloud-banner">Board mode · Receives data over USB only. No commands or settings are sent to the board, and Firebase is not used. Data is lost on refresh.<br />{data.connected ? <button className="button secondary" disabled={busy} onClick={disconnectBoard}>Disconnect USB</button> : <button className="button secondary" disabled={busy} onClick={connectBoard}>Connect board via USB</button>}</div>}
          {error && <div className="alert error" role="alert">{error}<button onClick={() => setError('')} aria-label="Close">×</button></div>}
          {notice && <div className="alert notice" role="status">{notice}<button onClick={() => setNotice('')} aria-label="Close">×</button></div>}
          {tab === 'live' && <>
            <Live status={status} online={online} remaining={remaining} tone={tone} names={names} canControl={canControl} send={send} mode={mode} pending={Boolean(data.command || awaitingNext)} />
            <section id="game-setup" className="game-setup" aria-label="Game setup">
              {mode === 'usb' ? <BoardSetup status={status} /> : <Setup key={`${mode}-${JSON.stringify(data.config)}`} config={config} status={status} online={online} busy={busy || Boolean(awaitingConfig)} save={saveConfig} />}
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
    <PageHeading kicker="LIVE GAME" title="Game on" description="View the timer and set up your game in one place." />
    <div className="live-grid">
      <section className="timer-card">
        <div className="card-top"><span className="label">CURRENT TURN</span><span className="status-pill"><i />{status ? stateLabels[status.state] : 'Waiting for data'}</span></div>
        <div className="timer-content">
          <div className={`timer-ring ${tone}`} style={{ '--progress': `${remaining < 0 ? 100 : progress * 100}%` }}>
            <div className="timer-inner">
              <span className="timer-label">{remaining < 0 ? 'Overtime' : 'Time remaining'}</span>
              <strong>{status ? formatTime(remaining) : '--:--'}</strong>
              <span className="timer-sub">{status ? `${status.limit_s} seconds / turn` : 'Waiting for device data'}</span>
              {status && <span className="timer-percent">{remaining < 0 ? 'Time limit exceeded' : `${Math.ceil(progress * 100)}% remaining`}</span>}
            </div>
          </div>
          <div className="turn-info"><div className="eyebrow">IT'S YOUR TURN</div><h2>{playing ? playerName(names, status.player) : 'Ready when you are'}</h2><p>{playing ? `Player ${status.player} of ${status.players}` : 'Set up your table and start the game.'}</p><div className="turn-divider" /><div className="next-label">UP NEXT</div><div className="next-name">{next ? playerName(names, next) : '—'}</div><div className="turn-number">TURN {String(status?.turn_no || 0).padStart(2, '0')}</div></div>
        </div>
        {status && remaining >= 0 && <p className="timer-legend">Pastel = time remaining · Dark = time elapsed</p>}
        {!online && <p className="offline-note">The device is offline or has not sent data. The displayed time may be outdated.</p>}
        {mode === 'firebase' && pending && <p className="offline-note">Waiting for the device to receive the command or update the turn.</p>}
        {mode !== 'usb' && <div className="controls">
          {status && ['SETUP', 'READY'].includes(status.state) && <button className="button primary" disabled={!canControl} onClick={() => send('START')}>▶ &nbsp; Start game</button>}
          {status?.state === 'RUN' && <button className="button primary" disabled={!canControl} onClick={() => send('PAUSE')}>Ⅱ &nbsp; Pause</button>}
          {status?.state === 'PAUSE' && <button className="button primary" disabled={!canControl} onClick={() => send('RESUME')}>▶ &nbsp; Resume</button>}
          {playing && <button className="button secondary" disabled={!canControl || status.state !== 'RUN'} onClick={() => send('NEXT')}>End turn →</button>}
          {playing && <button className="button secondary" disabled={!canControl} onClick={() => send('END')}>End game</button>}
          <button className="button ghost" disabled={!canControl} onClick={() => send('RESET')}>↻ &nbsp; Reset</button>
        </div>}
        {mode === 'usb' && <p className="control-hint">Turn the encoder to set up · Press the encoder to start or pause/resume · Press the button to end a turn · Hold for 2 seconds to end the game</p>}
        {mode === 'firebase' && <p className="control-hint">Sending a command does not confirm that the device acted on it. Check the updated status. End turn requires firmware that supports NEXT.</p>}
      </section>
      <section className="mini-card players-card"><div className="card-top"><span className="label">AROUND THE TABLE</span></div><h3>Players <span>{status?.players || '—'}</span></h3><div className="player-list">{status ? Array.from({ length: status.players }, (_, i) => <div className="player-row" key={i}><span className={`avatar avatar-${i % 4}`}>{String(i + 1).padStart(2, '0')}</span><span>{playerName(names, i + 1)}</span>{playing && status.player === i + 1 && <span className="playing-tag">PLAYING</span>}</div>) : <p className="muted">Waiting for device data</p>}</div><a className="text-button" href="#game-setup">{mode === 'usb' ? 'View board settings' : 'Game setup'} ↓</a></section>
    </div>
  </>;
}

function BoardSetup({ status }) {
  return <>
    <h2 className="setup-heading">Board settings</h2>
    <section className="panel setup-form">
      <div className="section-title"><span className="section-number">01</span><div><h3>Current board settings</h3><p>Adjust using the rotary encoder on the device.</p></div></div>
      <div className="field-grid"><div>Number of players <strong>{status ? status.players : '—'}</strong></div><div>Time per turn <strong>{status ? `${status.limit_s} seconds` : '—'}</strong></div></div>
      <p className="offline-note">The STM32 does not send names, so players are shown as Player 1, Player 2, etc.</p>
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
    <h2 className="setup-heading">Game setup</h2>
    <form className="panel setup-form" onSubmit={submit}>
      <div className="section-title"><span className="section-number">01</span><div><h3>Game settings</h3><p>Start with your table's rules.</p></div></div>
      <div className="field-grid"><label>Number of players<select value={players} onChange={(e) => setPlayers(Number(e.target.value))}>{[2, 3, 4, 5, 6].map((n) => <option key={n} value={n}>{n} players</option>)}</select></label><label>Time per turn (seconds)<input type="number" min="10" max="300" step="5" required value={limit} onChange={(e) => setLimit(e.target.value)} /><small>10–300 seconds, in increments of 5 seconds</small></label></div>
      <div className="section-title names-title"><span className="section-number">02</span><div><h3>Meet the players</h3><p>Enter a name for everyone at the table.</p></div></div>
      <div className="name-grid">{Array.from({ length: players }, (_, i) => <label key={i}>Player {i + 1}<input required maxLength={16} placeholder={`Player ${i + 1}`} value={names[i + 1] || ''} onChange={(e) => setNames({ ...names, [i + 1]: e.target.value })} /></label>)}</div>
      {validation && <p className="field-error" role="alert">{validation}</p>}
      {locked && <p className="offline-note">The device must be online and not in a game to save settings.</p>}
      <button className="button primary save-button" disabled={locked || busy}>Save settings &nbsp; ↗</button>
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
  const barData = [{ label: 'Average time', data: stats.map((item) => item.mean === null ? null : item.mean / 1000), backgroundColor: colors, borderRadius: 6 }];
  const lineData = stats.map((item, index) => ({ label: item.name, data: turns.map((turn) => turn.player === item.player ? turn.duration_ms / 1000 : null), borderColor: colors[index], backgroundColor: colors[index], spanGaps: true, tension: 0.25, pointRadius: 4 }));
  return <>
    <PageHeading kicker="GAME STATS" title="The story so far" description="The story of each turn, in numbers." right={games.length > 0 && <label className="game-select">Select game <select value={activeGameId || ''} onChange={(e) => setSelectedGame(e.target.value)}>{games.map(([id, game]) => <option key={id} value={id}>{game.meta.started_at ? new Date(game.meta.started_at).toLocaleString('en-GB') : 'Unknown time'} · {id}</option>)}</select></label>} />
    {!activeGame ? <div className="panel empty"><h3>No game history yet</h3><p>Start a game and finish the first turn to see statistics here.</p></div> : <>
      {activeGame.meta.partial && <div className="alert notice">Connected after the game started: only turns received since connecting are shown. History may be incomplete.</div>}
      <div className="summary-grid"><div className="summary-card"><span>GAME STATUS</span><strong>{activeGame.meta.ended_at ? 'Ended' : activeGame.meta.started_at && now - activeGame.meta.started_at > 3600000 ? 'Unfinished' : 'Playing'}</strong><small>#{activeGameId}</small></div><div className="summary-card"><span>TOTAL TURNS</span><strong>{turns.length}</strong><small>Recorded turns</small></div><div className="summary-card"><span>LONGEST TURN</span><strong>{slowest ? formatTime(slowest.duration_ms) : '—'}</strong><small>{slowest ? playerName(activeGame.meta.names, slowest.player) : 'No data yet'}</small></div><div className="summary-card accent"><span>TABLE MVP</span><strong>{played.length ? [...played].sort((a, b) => a.mean - b.mean)[0].name : '—'}</strong><small>Lightning · Fastest average</small></div></div>
      {turns.length ? <><div className="chart-grid"><section className="panel"><div className="chart-heading"><div><span className="label">PLAYER COMPARISON</span><h3>Average time per turn</h3></div></div><ChartView type="bar" labels={labels} datasets={barData} /></section><section className="panel"><div className="chart-heading"><div><span className="label">TURN BY TURN</span><h3>Turn durations</h3></div></div><ChartView type="line" labels={turns.map((turn) => `T${turn.turn_no}`)} datasets={lineData} /></section></div>
      <section className="panel table-panel"><div className="chart-heading"><div><span className="label">THE BREAKDOWN</span><h3>Player statistics</h3></div></div><div className="table-scroll"><table><thead><tr><th>Player</th><th>Turns</th><th>Average</th><th>Median</th><th>Longest</th><th>Overtime</th><th>Total overtime</th></tr></thead><tbody>{stats.map((s) => <tr key={s.player}><td>{s.name}</td><td>{s.count}</td><td>{s.mean === null ? '—' : `${(s.mean / 1000).toFixed(1)} s`}</td><td>{s.median === null ? '—' : `${(s.median / 1000).toFixed(1)} s`}</td><td>{s.max === null ? '—' : `${(s.max / 1000).toFixed(1)} s`}</td><td>{s.overtimeCount} ({Math.round(s.overtimeRate * 100)}%)</td><td>{(s.totalOvertime / 1000).toFixed(1)} s</td></tr>)}</tbody></table></div>{played.length > 0 && <p className="stats-note">Table Thinker: {[...played].sort((a, b) => b.mean - a.mean)[0].name} · Lightning: {[...played].sort((a, b) => a.mean - b.mean)[0].name}</p>}</section></> : <div className="panel empty"><h3>No recorded turns yet</h3><p>Statistics will appear here after a turn ends.</p></div>}
    </>}
  </>;
}

function Credits() {
  const members = [
    ['Chiikawa - Sornchon Srichoonim (Boeing)', 'System Architect & Team Lead', 'Architecture, system integration, and testing', 'ChiikawaModerDesign.webp', 'Chiikawa'],
    ['Usagi - Pacharakamon Wattanasiri (Ice)', 'Embedded Developer', 'STM32 and device operation', 'UsagiModernDesign.webp', 'Usagi'],
    ['Rakku - Rahut Nopnirapath (Ooh)', 'UI/UX & Web', 'Web dashboard design and development', 'RakkoModernDesign.webp', 'Rakko'],
    ['Furuhonya - Pinnaraya Kantakanith (Pinn)', 'Connectivity & Cloud', 'ESP32, connectivity, and Firebase', 'FuruhonyaModernDesign.webp', 'Furuhonya'],
  ];
  return <>
    <PageHeading kicker="OUR TEAM" title="Credits" description="The Board Game Turn Timer team" />
    <ul className="credits-list">{members.map(([name, role, work, image, character]) => <li className="panel credit-card" key={name}>
      <img className="credit-image" src={`${import.meta.env.BASE_URL}images/${image}`} alt={`${character} character`} />
      <div><span className="label">{role}</span><h2>{name}</h2><p>{work}</p></div>
    </li>)}</ul>
  </>;
}

export default App;
