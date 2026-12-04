import { DEFAULT_CONFIG } from './game.js';

export function connectDemo(onData) {
  let config = structuredClone(DEFAULT_CONFIG);
  let game = null;
  let elapsed = 0;
  let lastTick = performance.now();
  let status = { game_id: null, state: 'SETUP', players: config.players, limit_s: config.limit_s, turn_no: 0, player: 0, remaining_ms: config.limit_s * 1000 };
  const games = {};

  function publish() {
    onData('status', { ...status, updated_at: Date.now() });
    onData('games', { ...games });
  }
  function tick() {
    const now = performance.now();
    if (status.state === 'RUN') {
      elapsed += now - lastTick;
      status.remaining_ms = config.limit_s * 1000 - Math.round(elapsed);
    }
    lastTick = now;
  }
  function finishTurn() {
    tick();
    const duration = Math.round(elapsed);
    const turn = { turn_no: status.turn_no, player: status.player, duration_ms: duration, overtime_ms: Math.max(0, duration - config.limit_s * 1000), ended_at: Date.now() };
    game.turns[`t${String(status.turn_no).padStart(3, '0')}`] = turn;
  }
  function command(cmd) {
    tick();
    if (cmd === 'START' && ['SETUP', 'READY'].includes(status.state)) {
      const id = Math.floor(Math.random() * 0x100000000).toString(16).padStart(8, '0');
      game = { meta: { ...config, names: { ...config.names }, started_at: Date.now() }, turns: {} };
      games[id] = game;
      elapsed = 0;
      status = { ...status, game_id: id, state: 'RUN', turn_no: 1, player: 1, remaining_ms: config.limit_s * 1000 };
    } else if (cmd === 'NEXT' && status.state === 'RUN') {
      finishTurn();
      elapsed = 0;
      status = { ...status, turn_no: status.turn_no + 1, player: status.player % config.players + 1, remaining_ms: config.limit_s * 1000 };
    } else if (cmd === 'PAUSE' && status.state === 'RUN') {
      status.state = 'PAUSE';
    } else if (cmd === 'RESUME' && status.state === 'PAUSE') {
      status.state = 'RUN';
    } else if (cmd === 'END' && ['RUN', 'PAUSE'].includes(status.state)) {
      finishTurn();
      game.meta = { ...game.meta, ended_at: Date.now(), end_reason: 'USER', total_turns: status.turn_no };
      status.state = 'OVER';
    } else if (cmd === 'RESET') {
      if (game && ['RUN', 'PAUSE'].includes(status.state)) {
        game.meta = { ...game.meta, ended_at: Date.now(), end_reason: 'RESET', total_turns: status.turn_no - 1 };
      }
      game = null;
      elapsed = 0;
      status = { ...status, game_id: null, state: 'SETUP', turn_no: 0, player: 0, remaining_ms: config.limit_s * 1000 };
    } else {
      throw new Error('This command is not available in the current state.');
    }
    publish();
  }
  onData('config', config);
  onData('connected', true);
  onData('offset', 0);
  publish();
  const interval = setInterval(() => { tick(); publish(); }, 1000);
  return {
    close: () => clearInterval(interval),
    saveConfig: async (value) => {
      if (!['SETUP', 'READY', 'OVER'].includes(status.state)) throw new Error('Settings cannot be changed during a game. End or reset the game first.');
      config = structuredClone(value);
      status = { ...status, game_id: null, state: 'READY', players: config.players, limit_s: config.limit_s, turn_no: 0, player: 0, remaining_ms: config.limit_s * 1000 };
      onData('config', config);
      publish();
    },
    command: async (cmd) => command(cmd),
  };
}
