// Original silhouettes on a shared 64-unit grid. The inset marks are light
// on the black army so that the details survive at small mobile sizes.
const shapes = {
  p: `<path d="M16 53v-2c0-5 6-5 8-9l3-10a10 10 0 1 1 10 0l3 10c2 4 8 4 8 9v2Z"/>
      <path d="M23 33h18l-1 4H24Z"/><path d="M16 49h32l2 6H14Z"/>
      <path class="inset" d="M25 35h14M18 50h28"/>`,
  r: `<path d="M13 10h9v7h6v-7h8v7h6v-7h9v13l-7 5v14l5 5v3H15v-3l5-5V28l-7-5Z"/>
      <path d="M20 28h24M14 23h36M20 42h24M15 47h34" class="inset"/>
      <path d="M14 50h36l2 6H12Z"/><path class="inset" d="M16 51h32"/>`,
  n: `<path d="M15 50c1-8 6-10 13-15 4-3 5-5 6-9-2 3-5 5-10 5l-6 6-7-2-2-6 10-14 8-4 1-7 6 6c15 2 22 18 16 40Z"/>
      <path class="inset" d="M39 16c8 7 8 17 5 26M13 32l2-2M18 46h29"/>
      <path d="M20 21l6-3-2 5h-4Z" class="eye"/>
      <path d="M14 49h36l2 7H12Z"/><path class="inset" d="M16 50h32"/>`,
  b: `<path d="M21 40c-3-3-6-5-6-10 0-6 6-12 17-21 11 9 17 15 17 21 0 5-3 7-6 10l-1 4c8 4 10 4 10 10-8 2-14 1-20-3-6 4-12 5-20 3 0-6 2-6 10-10Z"/>
      <circle cx="32" cy="9" r="4"/><path d="M21 40h22M22 44h20M39 17l-8 11M24 36q8-3 16 0" class="inset"/>`,
  q: `<path d="M18 39 9 19l13 9-2-15 9 12 3-17 3 17 9-12-2 15 13-9-9 20-3 5 6 6v5H15v-5l6-6Z"/>
      <circle cx="9" cy="18" r="3.6"/><circle cx="20" cy="12" r="3.6"/><circle cx="32" cy="8" r="3.6"/>
      <circle cx="44" cy="12" r="3.6"/><circle cx="55" cy="18" r="3.6"/>
      <path class="inset" d="M18 38q14-6 28 0M21 43q11-4 22 0M16 50h32"/>`,
  k: `<path d="M19 43v-4C5 33 8 17 19 19q6 1 9 6-2-8 4-11 6 3 4 11 3-5 9-6c11-2 14 14 0 20v4l4 6v6H15v-6Z"/>
      <path d="M32 5v9m-5-5h10" stroke-width="4.4"/>
      <path class="inset" d="M32 22v11M19 39q13-6 26 0M19 43q13-5 26 0M16 49q16-5 32 0"/>`,
};

export const names = { k: 'king', q: 'queen', r: 'rook', b: 'bishop', n: 'knight', p: 'pawn' };
export function color(pc) { return pc === pc.toUpperCase() ? 'w' : 'b'; }
export function piece(pc) {
  if (!pc) return '';
  return `<svg aria-hidden="true" viewBox="0 0 64 64" class="piece ${color(pc)}" stroke-width="2.35"
    stroke-linecap="round" stroke-linejoin="round">${shapes[pc.toLowerCase()]}</svg>`;
}
