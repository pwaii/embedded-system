export const DEFAULT_CONFIG = {
  players: 4,
  limit_s: 20,
  names: { 1: 'Player 1', 2: 'Player 2', 3: 'Player 3', 4: 'Player 4' },
};

export function playerName(names, player) {
  return names?.[player] || `Player ${player}`;
}

export function formatTime(ms) {
  const seconds = Math.ceil(Math.abs(ms) / 1000);
  return `${ms < 0 ? '+' : ''}${String(Math.floor(seconds / 60)).padStart(2, '0')}:${String(seconds % 60).padStart(2, '0')}`;
}

export function timerTone(state, remaining, limit) {
  if (state === 'PAUSE') return 'paused';
  if (remaining < 0) return 'overtime';
  const ratio = remaining / (limit * 1000);
  if (ratio > 0.3) return 'good';
  if (ratio >= 0.1) return 'warning';
  return 'danger';
}

export function statsForGame(game) {
  if (!game?.meta) return [];
  const turns = Object.values(game.turns || {}).filter(Boolean);
  return Array.from({ length: game.meta.players }, (_, index) => {
    const player = index + 1;
    const own = turns.filter((turn) => turn.player === player);
    const durations = own.map((turn) => turn.duration_ms).sort((a, b) => a - b);
    const middle = Math.floor(durations.length / 2);
    const overtime = own.filter((turn) => turn.overtime_ms > 0);
    return {
      player,
      name: playerName(game.meta.names, player),
      count: own.length,
      mean: own.length ? durations.reduce((sum, duration) => sum + duration, 0) / own.length : null,
      median: own.length ? (durations.length % 2 ? durations[middle] : (durations[middle - 1] + durations[middle]) / 2) : null,
      max: own.length ? durations[durations.length - 1] : null,
      overtimeCount: overtime.length,
      overtimeRate: own.length ? overtime.length / own.length : 0,
      totalOvertime: own.reduce((sum, turn) => sum + turn.overtime_ms, 0),
    };
  });
}

export function validateConfig(config) {
  if (!Number.isInteger(config.players) || config.players < 2 || config.players > 6) return 'The number of players must be between 2 and 6.';
  if (!Number.isInteger(config.limit_s) || config.limit_s < 10 || config.limit_s > 300 || config.limit_s % 5 !== 0) return 'The time limit must be 10–300 seconds in increments of 5 seconds.';
  for (let i = 1; i <= config.players; i += 1) {
    const name = config.names?.[i]?.trim();
    if (!name || name.length > 16) return `Player ${i}'s name must be 1–16 characters long.`;
  }
  return '';
}
