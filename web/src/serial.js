const STATES = new Set(['SETUP', 'READY', 'RUN', 'PAUSE', 'OVER']);
const GAME_ID = /^[0-9a-f]{8}$/;

function number(value, min, max) {
  if (!/^-?\d+$/.test(value || '')) throw new Error('Invalid number in the board message.');
  const parsed = Number(value);
  if (!Number.isSafeInteger(parsed) || parsed < min || parsed > max) throw new Error('Number from the board is out of range.');
  return parsed;
}

function gameId(value, allowEmpty = false) {
  if (allowEmpty && value === '-') return null;
  if (!GAME_ID.test(value || '')) throw new Error('Invalid game_id from the board.');
  return value;
}

function settings(players, limit) {
  const result = { players: number(players, 2, 6), limit_s: number(limit, 10, 300) };
  if (result.limit_s % 5 !== 0) throw new Error('The board time limit must be in increments of 5 seconds.');
  return result;
}

export function parseSerialLine(line) {
  const fields = line.split(',');
  const [type] = fields;
  if (type === 'STATE' && fields.length === 8) {
    const id = gameId(fields[1], true);
    const state = fields[2];
    if (!STATES.has(state)) throw new Error('Invalid state from the board.');
    const config = settings(fields[3], fields[4]);
    const turn_no = number(fields[5], 0, 999);
    const player = number(fields[6], 0, config.players);
    if (['RUN', 'PAUSE'].includes(state) && (!id || !turn_no || !player)) throw new Error('STATE during a game must include a game, turn, and player.');
    return { type, status: { game_id: id, state, ...config, turn_no, player, remaining_ms: number(fields[7], -9999999, 9999999) } };
  }
  if (type === 'START' && fields.length === 4) return { type, id: gameId(fields[1]), ...settings(fields[2], fields[3]) };
  if (type === 'TURN' && fields.length === 6) return {
    type, id: gameId(fields[1]), turn_no: number(fields[2], 1, 999), player: number(fields[3], 1, 6),
    duration_ms: number(fields[4], 0, 9999999), overtime_ms: number(fields[5], 0, 9999999),
  };
  if (type === 'END' && fields.length === 4 && ['USER', 'RESET'].includes(fields[3])) return { type, id: gameId(fields[1]), total_turns: number(fields[2], 0, 999), reason: fields[3] };
  if (['HELLO', 'ACK', 'ERR', 'WIFI'].includes(type)) return { type };
  throw new Error('The board message does not match the protocol.');
}

export function createSerialReceiver(onData, onError) {
  let buffer = '';
  let discarding = false;
  const games = {};

  function publishGames() { onData('games', { ...games }); }
  function handle(line) {
    try {
      const message = parseSerialLine(line);
      const now = Date.now();
      if (message.type === 'STATE') {
        const status = { ...message.status, updated_at: now };
        if (status.game_id && !games[status.game_id]) {
          games[status.game_id] = { meta: { players: status.players, limit_s: status.limit_s, partial: true }, turns: {} };
          publishGames();
        }
        onData('status', status);
      } else if (message.type === 'START') {
        const existing = games[message.id];
        games[message.id] = { meta: { ...existing?.meta, players: message.players, limit_s: message.limit_s, started_at: now, partial: false }, turns: existing?.turns || {} };
        publishGames();
      } else if (message.type === 'TURN') {
        const game = games[message.id];
        if (!game) throw new Error('Received TURN before START or STATE; statistics cannot yet be recorded.');
        if (message.player > game.meta.players) throw new Error('The player number in TURN exceeds the number of players.');
        game.turns[`t${String(message.turn_no).padStart(3, '0')}`] = { turn_no: message.turn_no, player: message.player, duration_ms: message.duration_ms, overtime_ms: message.overtime_ms, ended_at: now };
        publishGames();
      } else if (message.type === 'END') {
        const game = games[message.id];
        if (!game) throw new Error('Received END before START or STATE; statistics cannot yet be recorded.');
        game.meta = { ...game.meta, ended_at: now, end_reason: message.reason, total_turns: message.total_turns };
        publishGames();
      } else if (message.type === 'ERR') {
        throw new Error(`Board reported: ${line}`);
      }
    } catch (error) { onError(error); }
  }

  return (chunk) => {
    for (const char of chunk) {
      if (char === '\n') {
        if (!discarding && buffer) handle(buffer.replace(/\r$/, ''));
        buffer = '';
        discarding = false;
      } else if (!discarding) {
        buffer += char;
        if (buffer.length > 63) {
          onError(new Error('The board message exceeds 64 bytes.'));
          buffer = '';
          discarding = true;
        }
      }
    }
  };
}

export async function connectSerial(port, onData, onError) {
  await port.open({ baudRate: 115200, dataBits: 8, stopBits: 1, parity: 'none', flowControl: 'none' });
  let reader;
  let closing = false;
  let closePromise;
  const receive = createSerialReceiver(onData, onError);
  const decoder = new TextDecoder();
  onData('connected', true);
  onData('offset', 0);

  async function read() {
    try {
      reader = port.readable.getReader();
      while (!closing) {
        const { value, done } = await reader.read();
        if (done) break;
        receive(decoder.decode(value, { stream: true }));
      }
      if (!closing) onError(new Error('The USB connection was disconnected.'));
    } catch (error) {
      if (!closing) onError(new Error(`Failed to read from USB: ${error.message}`));
    } finally {
      reader?.releaseLock();
      reader = null;
      onData('connected', false);
      if (!closing) {
        try { await port.close(); } catch (error) { onError(new Error(`Failed to close the USB port: ${error.message}`)); }
      }
    }
  }
  const readPromise = read();
  return {
    close: () => {
      if (!closePromise) closePromise = (async () => {
        closing = true;
        if (reader) await reader.cancel();
        await readPromise;
        if (port.readable || port.writable) await port.close();
      })();
      return closePromise;
    },
  };
}
