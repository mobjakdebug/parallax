import { piece, color, names } from './pieces.js';

const $ = id => document.getElementById(id);
const icons = {
  play: '<path d="M7 4l12 8-12 8Z"/>', chart: '<path d="M4 3v17h17M7 14l4-5 4 3 6-8"/>',
  board: '<rect x="3" y="3" width="18" height="18" rx="3"/><path d="M9 3v18m6-18v18M3 9h18M3 15h18"/>',
  plus: '<path d="M5 12h14M12 5v14"/>', x: '<path d="m6 6 12 12M6 18 18 6"/>',
  sliders: '<path d="M3 6h5m4 0h9M3 12h11m4 0h3M3 18h3m4 0h11"/><circle cx="10" cy="6" r="2"/><circle cx="16" cy="12" r="2"/><circle cx="8" cy="18" r="2"/>',
  branch: '<circle cx="6" cy="6" r="2.5"/><circle cx="6" cy="18" r="2.5"/><circle cx="18" cy="6" r="2.5"/><path d="M6 15.5v-7M18 8.5c0 8-12 1-12 7"/>',
  info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v5m0-9v.5"/>',
  list: '<path d="M8 6h13M8 12h13M8 18h13M3 6h.5M3 12h.5M3 18h.5"/>',
  first: '<path d="M5 5v14M18 5l-7 7 7 7"/>', back: '<path d="m15 5-7 7 7 7"/>',
  next: '<path d="m9 5 7 7-7 7"/>', last: '<path d="M19 5v14M6 5l7 7-7 7"/>',
  flip: '<path d="M3 9V4m0 5h5M21 15v5m0-5h-5M3 9a9.5 9.5 0 0 1 17-2M21 15a9.5 9.5 0 0 1-17 2"/>',
  undo: '<path d="M4 10h10a5 5 0 0 1 0 10H8M10 4l-6 6 6 6"/>',
  user: '<circle cx="12" cy="8" r="4"/><path d="M4 21a8 7 0 0 1 16 0"/>',
  copy: '<rect x="8" y="8" width="12" height="13" rx="2"/><path d="M15 5V3H4v12h1"/>',
};
const icon = key => `<svg viewBox="0 0 24 24" aria-hidden="true">${icons[key]}</svg>`;
document.querySelectorAll('i[data-icon]').forEach(el => { el.innerHTML = icon(el.dataset.icon); });

const files = 'abcdefgh';
const opposite = side => side === 'w' ? 'b' : 'w';
const sideName = side => side === 'w' ? 'White' : 'Black';
const seed = () => crypto.getRandomValues(new Uint32Array(1))[0] & 0x7fffffff;
const historyKey = 'parallax.game.1';
const humanLimit = 2800;
const initial = () => ({ fen: '', moves: [], san: [], captures: [], cursor: 0, side: 'w', view: 'w',
                         analysis: false, elo: 1500, max: false, seed: seed() });
// Example URLs select a built-in position. The entire tab, including any
// variations or imports, stays separate from the saved game at /.
const example = new Map([
  ['promotion', {name:'The last pawn', puzzle:true, fen:'K7/1P6/k7/8/8/1N6/8/8 w - - 99 1'}],
  ['evans', {name:'Evans Gambit', pgn:'1. e4 e5 2. Nf3 Nc6 3. Bc4 Bc5 4. b4 Bxb4 5. c3 Ba5 6. d4 exd4 7. O-O d6 8. cxd4 Bb6 *',
    note:'White gave up a pawn to gain time. Compare the best lines with the move forecast in Play at 1500.'}],
  ['repetition', {name:'Down a queen', pgn:'[SetUp "1"]\n[FEN "8/6Q1/8/8/7k/8/8/5K2 w - - 60 1"]\n\n1. Qh7+ Kg4 2. Qg7+ Kh4 3. Qh7+ Kg4 4. Qg7+ *',
    note:'Black can repeat a position for the third time. What happens if we keep the board and the clock but remove the moves?',
    compare:'diagram', action:'Remove move history'}],
  ['diagram', {name:'Down a queen', fen:'8/6Q1/8/8/6k1/8/8/5K2 b - - 67 4',
    note:'Without the earlier moves, Black has no repetition claim. Restore the history to see how the best defense changes.',
    compare:'repetition', action:'Restore move history'}],
]).get(new URLSearchParams(location.search).get('example'));
let study = example, opening = example?.pgn, revealed = false;
let game = initial();
let state, turn, board = {}, selected = '', focus = 'e2', drag, hover, pendingPromotion;
let loading = true, thinking = false, error = '', epoch = 0, request, timer;
let result, candidate, arrow = '', looks = 3, preview = null, chosenLine = '';
const review = () => game.cursor !== game.moves.length;
const theirTurn = () => !game.analysis && !review() && turn !== game.side && !state?.outcome;
const humanModel = () => !game.max && !game.analysis;
const guessing = () => study?.puzzle && !revealed && !game.cursor && game.analysis;
const movable = () => state && !preview && !loading && !state.outcome && (game.analysis || (!review() && turn === game.side));
const number = n => new Intl.NumberFormat('en', {notation: 'compact', maximumFractionDigits: 1}).format(n);
const percent = p => p < .0005 ? '<0.1%' : `${(p*100).toFixed(1)}%`;

function save() {
  if (example) return;
  try { localStorage.setItem(historyKey, JSON.stringify(game)); } catch { /* private session */ }
}

function restore() {
  try {
    const g = JSON.parse(localStorage.getItem(historyKey));
    if (!g || !Array.isArray(g.moves) || g.san.length !== g.moves.length || g.captures.length !== g.moves.length ||
        typeof g.fen !== 'string' || !/^[prnbqkPRNBQKwba-h0-9 /-]{0,128}$/.test(g.fen) || g.moves.length > 2048 ||
        !g.moves.every(m => typeof m === 'string' && /^[a-h][1-8][a-h][1-8][qrbn]?$/.test(m)) ||
        !Number.isInteger(g.seed) || g.seed < 0 || g.seed > 2147483647 ||
        typeof g.analysis !== 'boolean' || typeof g.max !== 'boolean' ||
        !Number.isInteger(g.cursor) || g.cursor < 0 || g.cursor > g.moves.length || !['w','b'].includes(g.side) ||
        !['w','b'].includes(g.view) || !Number.isInteger(g.elo) || g.elo < 400 || g.elo > humanLimit ||
        !g.san.every(m => typeof m === 'string' && /^[a-zA-Z0-9+#=\-]+$/.test(m)) ||
        !g.captures.every(c => typeof c === 'string' && /^[prnbqPRNBQ]?$/.test(c))) return;
    game = {...initial(), ...g};
  } catch { /* start a new board if there is no usable save */ }
}

async function position(data, signal, update) {
  const res = await fetch(update ? '/api/analysis' : '/api/position', {method: 'POST', headers: {'Content-Type': 'application/json'},
    body: JSON.stringify(data), signal});
  if (!res.ok) throw new Error((await res.json()).error || 'Position unavailable');
  if (!update) return res.json();
  const reader = res.body.getReader(), decoder = new TextDecoder();
  let partial = '', current;
  for (;;) {
    const {value,done} = await reader.read();
    if (done) break;
    partial += decoder.decode(value,{stream:true});
    const lines = partial.split('\n');
    partial = lines.pop();
    for (const line of lines) {
      current = JSON.parse(line);
      if (current.error) throw new Error(current.error);
      if (current.search) update(current.search);
    }
  }
  if (!current || partial) throw new Error('Analysis interrupted.');
  return current;
}

function unpack(fen) {
  const squares = {};
  fen.split(' ')[0].split('/').forEach((row, r) => {
    let f = 0;
    for (const ch of row) {
      if (/\d/.test(ch)) f += Number(ch);
      else squares[files[f++] + (8-r)] = ch;
    }
  });
  return squares;
}

// Only the most recent requested position may change the board. In
// particular a late reply cannot survive undo, a mode change or a new game.
function cancel() {
  ++epoch;
  request?.abort();
  clearTimeout(timer);
  thinking = false;
  preview = null;
  chosenLine = '';
  $('game').classList.remove('preview');
  endDrag();
  if ($('promotion-dialog').open) $('promotion-dialog').close();
}

async function refresh(preloaded) {
  cancel();
  const ticket = epoch;
  request = new AbortController();
  const {signal} = request;
  loading = true;
  selected = arrow = error = '';
  result = candidate = null;
  try {
    if (opening) {
      const pos = await position({pgn:opening}, signal);
      if (ticket !== epoch) return;
      loadGame(pos);
      opening = null;
    }
    const data = {fen: game.fen, moves: game.moves.slice(0,game.cursor)};
    const current = preloaded || await position(data, signal);
    if (ticket !== epoch) return;
    state = current;
    board = unpack(current.fen);
    turn = current.fen.split(' ')[1];
    loading = false;
    thinking = !state.outcome && !guessing();
    save();
    render();
    if (!thinking) return;
    const engineMove = theirTurn();
    // A turn is played with a single best line; analysis is always MultiPV.
    const start = performance.now();
    const ms = game.analysis ? Number($('time').value) : game.max ? (engineMove ? 1000 : 380) : 400;
    const live = search => {
      if (ticket !== epoch) return;
      result = search;
      if (preview) return;
      renderInsight();
      renderStatus();
    };
    const evaluated = await position({...data, ms, seed:game.seed, elo:humanModel() ? game.elo : null,
                                      analyse: !engineMove && !humanModel()}, signal,game.analysis ? live : null);
    if (ticket !== epoch) return;
    result = evaluated.search;
    if (!result || !state.moves[result.best]) throw new Error('No legal reply returned.');
    if (!engineMove) thinking = false;
    if (preview) return;
    renderInsight();
    renderStatus();
    if (engineMove) timer = setTimeout(() => {
      if (ticket === epoch && theirTurn()) play(result.best);
    }, Math.max(0, 330-(performance.now()-start)));
  } catch (e) {
    if (ticket !== epoch) return;
    thinking = false;
    error = e.message;
    renderInsight();
    renderStatus();
  }
}

function play(move) {
  if (!state?.moves[move] || loading || state.outcome) return;
  let taken = board[move.slice(2,4)] || '';
  if (!taken && board[move.slice(0,2)].toLowerCase() === 'p' && move[0] !== move[2]) taken = turn === 'w' ? 'p' : 'P';
  for (const field of ['moves','san','captures']) game[field].length = game.cursor;
  game.moves.push(move);
  game.san.push(state.moves[move]);
  game.captures.push(taken);
  game.cursor++;
  focus = move.slice(2,4);
  refresh();
}

function destinations(from) {
  return Object.keys(state?.moves || {}).filter(m => m.startsWith(from));
}

function selectSquare(sq) {
  if (!movable()) return;
  if (selected) {
    const matches = destinations(selected).filter(m => m.slice(2,4) === sq);
    if (matches.length > 1) {
      pendingPromotion = selected + sq;
      $('promotions').innerHTML = ['q','r','b','n'].map(pc => `<button aria-label="${names[pc]}" data-promo="${pc}">${piece(turn === 'w' ? pc.toUpperCase() : pc)}</button>`).join('');
      $('promotion-dialog').showModal();
      return;
    }
    if (matches.length === 1) { play(matches[0]); return; }
  }
  selected = selected !== sq && board[sq] && color(board[sq]) === turn ? sq : '';
  focus = sq;
  arrow = '';
  paintSelection();
}

function coordinates(index) {
  const i = game.view === 'w' ? index : 63-index;
  return files[i%8] + (8-Math.floor(i/8));
}

function renderBoard() {
  const wasFocused = $('board').contains(document.activeElement);
  const last = preview ? preview.line.pv[preview.index] : game.moves[game.cursor-1] || '';
  const layout = preview?.board || board;
  const check = preview ? /[+#]$/.test(preview.san[preview.index]) : state.check;
  const squares = [];
  for (let i = 0; i < 64; ++i) {
    const sq = coordinates(i), pc = layout[sq];
    const description = pc ? `${sideName(color(pc))} ${names[pc.toLowerCase()]}` : 'empty';
    const cls = ['sq'];
    if ((Math.floor(i/8) + i) % 2) cls.push('dark');
    if (last.slice(0,2) === sq || last.slice(2,4) === sq) cls.push('last');
    if (pc) {
      cls.push('occupied');
      if (movable() && color(pc) === turn) cls.push('movable');
      if (check && pc.toLowerCase() === 'k' && color(pc) === (preview?.turn || turn)) cls.push('check');
    }
    const rank = i%8 ? '' : `<span class="coord rank">${sq[1]}</span>`;
    const file = i<56 ? '' : `<span class="coord file">${sq[0]}</span>`;
    squares.push(`<button class="${cls.join(' ')}" data-square="${sq}" aria-label="${sq}, ${description}" tabindex="${sq===focus ? 0 : -1}">${piece(pc)}${rank}${file}</button>`);
  }
  $('board').innerHTML = squares.join('');
  paintSelection();
  if (wasFocused) $('board').querySelector('[tabindex="0"]').focus({preventScroll:true});
}

function paintSelection() {
  const targets = new Set(selected ? destinations(selected).map(m => m.slice(2,4)) : []);
  for (const square of $('board').children) {
    const sq = square.dataset.square;
    square.classList.toggle('selected', sq === selected);
    square.classList.toggle('target', targets.has(sq));
    square.tabIndex = sq === focus ? 0 : -1;
  }
  drawArrow();
}

function drawArrow() {
  const layer = $('arrows');
  layer.replaceChildren();
  if (!arrow || selected) return;
  function xy(sq) {
    const x = files.indexOf(sq[0])*100+50, y = (8-Number(sq[1]))*100+50;
    return game.view === 'w' ? [x,y] : [800-x,800-y];
  }
  const [x,y] = xy(arrow), [xx,yy] = xy(arrow.slice(2));
  const len = Math.hypot(xx-x,yy-y);
  const angle = Math.atan2(yy-y, xx-x)*180/Math.PI;
  layer.innerHTML = `<path transform="translate(${x} ${y}) rotate(${angle})" opacity=".87" fill="#e69b2f" stroke="#724205" stroke-width="1.7" stroke-linejoin="round" d="M18 -8H${len-41}v-15L${len-7} 0l-34 23V8H18a8 8 0 0 1 0-16Z"/>`;
}

function renderPlayer(id, side) {
  const engine = !game.analysis && game.side !== side;
  const label = game.analysis ? sideName(side) : engine ? 'Parallax' : 'You';
  const avatar = game.analysis ? piece(side==='w' ? 'K' : 'k') : engine ? '<img alt="" src="/logo.svg">' : `<i data-icon="user">${icon('user')}</i>`;
  const captures = game.captures.slice(0,game.cursor).concat(preview?.captures || []).filter(pc => pc && color(pc) !== side).sort();
  const material = {p:1,n:3,b:3,r:5,q:9,k:0};
  const difference = Object.values(preview?.board || board).reduce((s,pc) => s + material[pc.toLowerCase()] * (color(pc)===side ? 1 : -1), 0);
  const dot = side === (preview?.turn || turn) && !state.outcome ? `<span class="turn-dot ${engine && thinking?'busy':''}" title="To move"></span>` : '';
  $(id).innerHTML = `<div class="avatar ${engine?'engine':''}">${avatar}</div><div class="player-text"><strong>${label}</strong>
    ${engine ? `<small>${game.max ? 'Full power' : game.elo}</small>`:''}${game.analysis?'':`<span class="side-tag">${sideName(side)}</span>`}${dot}</div>
    <div class="captures">${captures.map(piece).join('')}${difference > 0 ? `<span>+${difference}</span>`:''}</div>`;
}

function renderStudy() {
  $('study').hidden = !study;
  if (!study) return;
  $('study-name').textContent = study.name;
  if (study.note) $('study-note').textContent = study.note;
  $('compare').hidden = !study.compare;
  if (study.compare) {
    $('compare').textContent = study.action;
    $('compare').href = `?example=${study.compare}`;
  }
  if (!study.puzzle) return;
  const move = game.cursor ? game.moves[0] : '';
  const prompt = $('study-prompt');
  prompt.hidden = false;
  $('study-choices').hidden = !guessing();
  $('solution').hidden = revealed && !move && game.analysis;
  let note;
  if (!move) {
    prompt.textContent = guessing() ? 'Which promotion wins?' : 'Four promotions, one win';
    note = guessing() ? 'One move before a fifty-move draw. Move the b7 pawn or choose a piece below.' :
      'Select a move in Analyze, then choose Explore line to see the continuation.';
  } else if (move === 'b7b8b') {
    prompt.textContent = 'b8=B wins!';
    note = 'Black can escape to b5 or b6. The bishop and knight can then force mate with help from the king.';
  } else if (move === 'b7b8n') {
    prompt.textContent = 'b8=N+ draws';
    note = 'Black escapes the check on b5 or b6. Two knights cannot force mate from here.';
  } else if (move === 'b7b8q' || move === 'b7b8r') {
    prompt.textContent = `${game.san[0]} stalemates`;
    note = 'The b-file is closed. White’s king covers a7 and the knight covers a5. Black has no legal move, and the king is not in check.';
  } else {
    prompt.textContent = `${game.san[0]} draws`;
    note = 'That makes 100 halfmoves without a capture or pawn move. Black can claim a draw.';
  }
  $('study-note').textContent = note;
}

function renderSettings() {
  $('play').setAttribute('aria-pressed', String(!game.analysis));
  $('analyze').setAttribute('aria-pressed', String(game.analysis));
  $('settings').hidden = game.analysis;
  $('analysis-settings').hidden = !game.analysis || guessing();
  $('history').hidden = !!study && !game.moves.length;
  renderStudy();
  strength.set(game);
}

// The last stop selects unrestricted search. Keep the previous human rating
// for the switch and saved games; the target must never become UCI_Elo.
function strengthControl(prefix, onChange) {
  const level = $(prefix+'level'), power = $(prefix+'max'), output = $(prefix+'elo');
  const target = Number(level.max), min = Number(level.min);
  let rating;
  function display(value) {
    const max = value >= (humanLimit + target) / 2;
    const n = max ? target : Math.min(value, humanLimit);
    level.value = n;
    power.checked = max;
    level.style.setProperty('--progress', `${100*(n-min)/(target-min)}%`);
    level.setAttribute('aria-valuetext', max ? `Full power, ${target} Elo target, unverified` : `${n} Elo, human style`);
    output.textContent = n;
    if (!prefix) {
      $('unit').textContent = max ? 'target · unverified' : 'Elo';
      $('level-name').textContent = max ? '1 s/move' : n < 900 ? 'Beginner' : n < 1300 ? 'Developing' : n < 1700 ? 'Intermediate' : n < 2100 ? 'Advanced' : n < 2400 ? 'Expert' : 'Master';
    }
  }
  function set({elo, max}) {
    rating = elo;
    display(max ? target : rating);
  }
  const read = () => ({elo:rating, max:power.checked});
  function commit(value) {
    display(value);
    if (!power.checked) rating = level.valueAsNumber;
    onChange?.(read());
  }
  level.oninput = () => display(level.valueAsNumber);
  level.onchange = () => commit(level.valueAsNumber);
  // Arrow keys cross the gap in one step in either direction.
  level.onkeydown = e => {
    if ((level.valueAsNumber === humanLimit && ['ArrowRight','ArrowUp'].includes(e.key)) ||
        (power.checked && ['ArrowLeft','ArrowDown'].includes(e.key))) {
      e.preventDefault();
      commit(power.checked ? humanLimit : target);
    }
  };
  power.onchange = () => commit(power.checked ? target : rating);
  return {set, read};
}

function moveIndex(index) {
  const f = game.fen.split(' ');
  return (Number(f[5] || 1)-1)*2 + Number(f[1] === 'b') + index;
}

function renderMoves() {
  const items = [];
  game.san.forEach((san,i) => {
    const n = moveIndex(i);
    if (i === 0 || n%2 === 0) items.push(`<span>${Math.floor(n/2)+1}.${n%2?'..':''}</span>`);
    items.push(`<button data-ply="${i+1}" class="${i+1 === game.cursor ? 'active' : ''}">${san}</button>`);
  });
  $('moves').innerHTML = items.join('') || '<div class="empty">No moves yet</div>';
  const active = $('moves').querySelector('.active');
  $('moves').scrollTop = active ? active.offsetTop - $('moves').offsetTop - 20 : 0;
  $('back').disabled = $('first').disabled = !game.cursor;
  $('next').disabled = $('last').disabled = !review();
  $('undo').disabled = !!preview || !game.cursor || (!game.analysis && game.cursor === 1 && game.side === 'b');
}

function score(cp, lowerBound = false) {
  const white = turn === 'w' ? cp : -cp;
  if (Math.abs(white) >= 30872) return `${white<0?'−':''}M${Math.ceil((31000-Math.abs(white))/2)}`;
  if (result?.tablebase) return white > 0 ? '1–0' : white < 0 ? '0–1' : '½–½';
  const bound = lowerBound ? (turn === 'w' ? '≥' : '≤') : '';
  return `${bound}${white>0?'+':white<0?'−':''}${(Math.abs(white)/100).toFixed(2)}`;
}

function tableResult(lead) {
  return lead > 0 ? 'White wins' : lead < 0 ? 'Black wins' : 'Draw';
}

function outcome() {
  if (state?.outcome === 'checkmate') return `${sideName(opposite(turn))} wins`;
  return 'Draw';
}

function metric(label,val) { return `<div class="metric"><span>${label}</span><b>${val}</b></div>`; }

function replyStats(c) {
  if ($('sampling').value === 'distinct' && looks > 1) {
    const i = looks === 3 ? 0 : 1;
    return {visible:c.visibility[i],risk:c.distinct[i]};
  }
  return {visible:1-(1-c.mass)**looks,risk:c.gaps[[1,3,12].indexOf(looks)]};
}

function renderDetail() {
  $('detail').hidden = !candidate;
  $('attention').hidden = !humanModel() || !candidate?.reply || !result?.scanned;
  if (!candidate) return;
  if (humanModel()) {
    const reply = result.scanned ? candidate.reply || 'None' : '—';
    const measured = result.scanned && candidate.reply;
    const {visible,risk} = replyStats(candidate);
    $('detail').innerHTML = metric('Best reply',reply) + metric('Visibility',measured ? percent(visible) : '—') +
      metric('Hidden risk',measured ? `${risk.toFixed(1)} cp` : '—');
  } else if (result.tablebase) {
    const lead = (turn === 'w' ? 1 : -1)*candidate.score;
    $('detail').innerHTML = metric('Source','Tablebase') + metric('Result',tableResult(lead)) + metric('Time',`${result.time} ms`);
  } else {
    $('detail').innerHTML = metric('Depth',result.depth) + metric('Nodes',number(result.nodes)) + metric('Speed',`${number(result.nps)}/s`);
  }
}

function renderInsight() {
  $('insight').hidden = !error && (guessing() || (study?.puzzle && game.cursor === 1 && state?.outcome));
  if (!error && guessing()) return;
  const panel = $('candidates');
  $('kind').textContent = humanModel() ? 'Move forecast' : 'Best lines';
  $('turn').textContent = turn ? sideName(turn) : '';
  $('turn').style.setProperty('--turn-color',turn==='w' ? '#e8ebdf' : '#0b0c0d');
  $('attention').hidden = $('detail').hidden = true;
  $('variation').hidden = true;
  if (game.analysis) {
    const cp = result?.lines[0]?.score;
    const lead = (turn === 'w' ? 1 : -1)*(cp || 0);
    const bound = result?.lines[0]?.lowerBound;
    $('eval').textContent = state?.outcome ? outcome() : cp == null ? '—' : score(cp,bound);
    $('advantage').textContent = state?.outcome || (cp == null ? 'Searching…' : result.tablebase ? tableResult(lead) :
      bound ? 'Score bound' : Math.abs(lead) < 25 ? 'Balanced' : lead>0 ? 'White leads' : 'Black leads');
    $('analysis-settings').querySelector('.balance span').style.width = `${50+50*Math.tanh(lead/480)}%`;
  }
  if (error) {
    panel.innerHTML = '<div class="load error"><span></span><br><button class="subtle" id="retry">Retry</button></div>';
    panel.querySelector('span').textContent = error;
    $('retry').onclick = () => refresh();
    return;
  }
  if (state?.outcome) {
    panel.innerHTML = `<div class="load"><b>${outcome()}</b>${state.outcome}<br><button class="primary" id="again">New game</button></div>`;
    if (example) $('again').textContent = 'Restart example';
    $('again').onclick = startOver;
    return;
  }
  if (!result) { panel.innerHTML = '<div class="load">Calculating moves…</div>'; return; }
  const list = humanModel() ? result.choices : result.lines;
  if (!list?.length) { panel.innerHTML = '<div class="load">No complete line in this time budget.</div>'; return; }
  candidate = list.find(c => c.move === chosenLine) || list[0];
  const focused = panel.contains(document.activeElement) ? document.activeElement.dataset.index : undefined;
  panel.innerHTML = list.slice(0,4).map((c,i) => {
    const label = state.moves[c.move];
    if (humanModel()) return `<button data-index="${i}" class="candidate ${i?'':'active'}" title="Inspect ${label}"><span>${label}</span><span class="bar"><span style="width:${Math.max(1,100*c.probability)}%"></span></span><span class="pct">${percent(c.probability)}</span></button>`;
    return `<button data-index="${i}" class="candidate line ${c===candidate?'active':''}" title="${c.san}"><span class="score">${score(c.score,c.lowerBound)}</span><span class="pv"><b>${label}</b>${c.san.substring(label.length)}</span></button>`;
  }).join('');
  if (focused !== undefined) panel.children[focused]?.focus({preventScroll:true});
  if (game.analysis && !selected) { arrow = candidate.move; drawArrow(); }
  $('variation').hidden = !game.analysis || !candidate.pv?.length;
  $('variation-steps').hidden = true;
  $('preview').hidden = false;
  renderDetail();
}

function renderStatus() {
  let message = error ? 'Engine unavailable' : state?.outcome ? outcome() : review() && !game.analysis ? 'Reviewing game' :
    theirTurn() ? 'Parallax is thinking' : game.analysis && thinking ? 'Analyzing' : game.analysis ? `${sideName(turn)} to move` : 'Your turn';
  if (state?.check && !state.outcome) message += ' · Check';
  if (preview) message = 'Exploring line';
  $('status').textContent = message;
  $('stats').textContent = preview ? 'Esc to return' : result?.tablebase ? `Tablebase · ${result.time} ms` :
    result ? `Depth ${result.depth} · ${number(result.nodes)} nodes · ${result.time} ms` : '';
}

function render() {
  renderBoard();
  renderPlayer('top',opposite(game.view));
  renderPlayer('bottom',game.view);
  renderSettings();
  renderMoves();
  renderInsight();
  renderStatus();
}

// A preview owns a snapshot of one PV. Later search updates may change
// the ranking, but cannot rewrite a line as the reader steps through it.
function explore(index) {
  const line = preview?.line || candidate;
  if (!game.analysis || !line?.positions?.length || loading) return;
  if (index < 0) { returnToGame(); return; }
  if (index >= line.positions.length) return;
  endDrag();
  selected = '';
  const san = line.san.trim().split(/\s+/), captures = [];
  let layout = board;
  for (let i = 0; i <= index; ++i) {
    const move = line.pv[i];
    const pc = layout[move.slice(2,4)];
    if (pc) captures.push(pc);
    else if (san[i].includes('x')) captures.push(color(layout[move.slice(0,2)]) === 'w' ? 'p' : 'P');
    layout = unpack(line.positions[i]);
  }
  const fen = line.positions[index];
  preview = {line,index,fen,board:layout,turn:fen.split(' ')[1],captures,san};
  arrow = line.pv[index+1] || '';
  $('game').classList.add('preview');
  $('preview').hidden = true;
  $('variation-steps').hidden = false;
  $('pv-next').disabled = index === line.pv.length-1;
  $('at-ply').textContent = `${index+1}/${line.pv.length} · ${san[index]}`;
  const ply = $('pv-ply');
  ply.hidden = line.pv.length < 2;
  ply.max = line.pv.length;
  ply.value = index+1;
  ply.setAttribute('aria-valuetext', $('at-ply').textContent);
  ply.style.setProperty('--progress', `${100*index/Math.max(1,line.pv.length-1)}%`);
  renderBoard();
  renderPlayer('top',opposite(game.view));
  renderPlayer('bottom',game.view);
  renderMoves();
  renderStatus();
}

function returnToGame() {
  if (!preview) return;
  preview = null;
  $('game').classList.remove('preview');
  render();
}

function goTo(n) {
  if (n < 0 || n > game.moves.length || n === game.cursor) return;
  game.cursor = n;
  refresh();
}

function startOver() {
  if (example) location.reload();
  else openGame();
}

function openGame() {
  $('start-game').elements.side.value = game.side;
  newStrength.set(game);
  $('new-dialog').showModal();
}

function pgn() {
  const outcome = preview ? (preview.san[preview.index].endsWith('#') ? 'checkmate' : '') : state.outcome;
  const end = !outcome ? '*' : outcome !== 'checkmate' ? '1/2-1/2' : (preview?.turn || turn) === 'w' ? '0-1' : '1-0';
  const player = side => game.analysis ? '?' : side === game.side ? 'Player' : 'Parallax';
  const tags = ['[Event "Parallax"]','[Site "Local"]','[Date "????.??.??"]','[Round "-"]',
    `[White "${player('w')}"]`, `[Black "${player('b')}"]`, `[Result "${end}"]`];
  if (game.fen) tags.push('[SetUp "1"]',`[FEN "${game.fen}"]`);
  const text = game.san.slice(0,game.cursor).concat(preview ? preview.san.slice(0,preview.index+1) : []).map((san,i) => {
    const n = moveIndex(i);
    return (n % 2 && i ? '' : `${Math.floor(n/2)+1}.${n%2?'..':''} `) + san;
  });
  return `${tags.join('\n')}\n\n${[...text,end].join(' ')}`;
}

async function copy(text,button) {
  try {
    await navigator.clipboard.writeText(text);
    const label = button.lastChild;
    const old = label.textContent;
    label.textContent = 'Copied';
    button.disabled = true;
    setTimeout(() => { label.textContent = old; button.disabled=false; },1300);
  } catch {
    $('fen-error').textContent = 'Clipboard access unavailable. Select and copy the text below.';
    const out = document.createElement('textarea');
    out.readOnly = true;
    out.value = text;
    $('fen-error').append(out);
    out.select();
  }
}

// Pointer capture keeps drag and tap on the same rules path, including
// en passant, castling and the four promotion choices returned by the engine.
function endDrag() {
  if (drag) drag.square.classList.remove('dragging');
  hover?.classList.remove('over');
  $('drag')?.remove();
  hover = drag = null;
}
$('board').onpointerdown = e => {
  const square = e.target.closest('.sq');
  if (!square || !movable() || e.button !== 0 || drag) return;
  const sq = square.dataset.square;
  if (!board[sq] || color(board[sq]) !== turn) { selectSquare(sq); return; }
  drag = {pointer:e.pointerId,square,sq,wasSelected:selected===sq,x:e.clientX,y:e.clientY};
  square.setPointerCapture(e.pointerId);
  selected = focus = sq;
  arrow = '';
  paintSelection();
};
$('board').onpointermove = e => {
  if (!drag || drag.pointer !== e.pointerId) return;
  if (!drag.ghost && Math.hypot(e.clientX-drag.x,e.clientY-drag.y) < 5) return;
  if (!drag.ghost) {
    drag.ghost = document.createElement('div');
    drag.ghost.id = 'drag';
    drag.ghost.innerHTML = piece(board[drag.sq]);
    document.body.append(drag.ghost);
    drag.square.classList.add('dragging');
  }
  drag.ghost.style.left = `${e.clientX}px`;
  drag.ghost.style.top = `${e.clientY}px`;
  hover?.classList.remove('over');
  hover = document.elementFromPoint(e.clientX,e.clientY)?.closest('.sq');
  hover?.classList.add('over');
};
$('board').onpointerup = e => {
  if (!drag || drag.pointer !== e.pointerId) return;
  const sq = document.elementFromPoint(e.clientX,e.clientY)?.closest('.sq')?.dataset.square;
  const shouldSelect = sq && (sq !== drag.sq || (!drag.ghost && drag.wasSelected));
  endDrag();
  if (shouldSelect) selectSquare(sq);
};
$('board').onpointercancel = endDrag;
$('board').onclick = e => {
  if (e.detail === 0 && e.target.closest('.sq')) selectSquare(e.target.closest('.sq').dataset.square);
};
$('board').onkeydown = e => {
  if (preview) return;
  const direction = {ArrowLeft:-1,ArrowRight:1,ArrowUp:-8,ArrowDown:8}[e.key];
  if (!direction) return;
  e.preventDefault();
  const i = [...$('board').children].indexOf(e.target);
  if (i+direction < 0 || i+direction > 63 || (Math.abs(direction)===1 && Math.floor(i/8)!==Math.floor((i+direction)/8))) return;
  focus = coordinates(i+direction);
  paintSelection();
  $('board').children[i+direction].focus({preventScroll:true});
};
$('promotions').onclick = e => {
  const suffix = e.target.closest('button')?.dataset.promo;
  if (!suffix) return;
  $('promotion-dialog').close();
  play(pendingPromotion + suffix);
};
$('candidates').onclick = e => {
  const item = e.target.closest('.candidate');
  if (!item || !result || loading) return;
  if (preview) { returnToGame(); return; }
  candidate = (humanModel() ? result.choices : result.lines)[item.dataset.index];
  if (!candidate) return;
  chosenLine = candidate.move;
  $('candidates').querySelector('.active')?.classList.remove('active');
  item.classList.add('active');
  selected = '';
  arrow = arrow === candidate.move ? '' : candidate.move;
  paintSelection();
  renderDetail();
};
$('preview').onclick = () => explore(0);
$('pv-back').onclick = () => explore(preview.index-1);
$('pv-next').onclick = () => explore(preview.index+1);
$('pv-ply').oninput = e => explore(Number(e.target.value)-1);
$('return').onclick = returnToGame;
$('attention').onclick = e => {
  if (!e.target.dataset.looks) return;
  looks = Number(e.target.dataset.looks);
  for (const button of $('attention').querySelectorAll('button')) button.setAttribute('aria-pressed', String(button === e.target));
  renderDetail();
};
$('sampling').onchange = () => {
  const last = $('attention').querySelector('button:last-child');
  last.textContent = last.dataset.looks = $('sampling').value === 'independent' ? '12' : '6';
  if (looks > 3) looks = Number(last.dataset.looks);
  renderDetail();
};
$('moves').onclick = e => { if (e.target.dataset.ply) goTo(Number(e.target.dataset.ply)); };
$('first').onclick = () => goTo(0);
$('back').onclick = () => goTo(game.cursor-1);
$('next').onclick = () => goTo(game.cursor+1);
$('last').onclick = () => goTo(game.moves.length);
$('flip').onclick = () => {
  if (!state || loading) return;
  endDrag();
  game.view = opposite(game.view);
  renderBoard();
  renderPlayer('top',opposite(game.view));
  renderPlayer('bottom',game.view);
  save();
};
$('undo').onclick = () => {
  if (loading) return;
  const steps = game.analysis || turn !== game.side ? 1 : 2;
  game.cursor = Math.max(0,game.cursor-steps);
  for (const field of ['moves','san','captures']) game[field].length = game.cursor;
  refresh();
};
// A change to the search settings leaves all legal moves intact. Keep the
// board playable while the new analysis starts, including during a drag.
function restartSearch() { refresh(loading ? null : state); }
const strength = strengthControl('', settings => {
  Object.assign(game, settings);
  restartSearch();
});
$('time').onchange = restartSearch;
$('analyze').onclick = () => { if (!game.analysis) { game.analysis = true; restartSearch(); } };
$('play').onclick = () => {
  if (!game.analysis || !state || loading) return;
  returnToGame();
  if (state.outcome) { startOver(); return; }
  game.analysis = false;
  if (review()) for (const field of ['moves','san','captures']) game[field].length = game.cursor;
  game.side = game.view;
  restartSearch();
};
$('new').onclick = openGame;
$('reset-study').onclick = startOver;
$('solution').onclick = () => {
  if (loading) return;
  revealed = true;
  game.analysis = true;
  game.cursor = 0;
  refresh();
};
const newStrength = strengthControl('new-');
$('start-game').onsubmit = e => {
  e.preventDefault();
  let side = e.target.elements.side.value;
  if (side === 'random') side = seed()%2 ? 'w' : 'b';
  game = {...initial(), side, view:side, ...newStrength.read()};
  $('new-dialog').close();
  refresh();
};
function loadGame(pos) {
  game = {...initial(),fen:pos.fen,view:game.view,analysis:true,elo:game.elo,max:game.max};
  for (const [move,notation,taken] of pos.history || []) {
    game.moves.push(move);
    game.san.push(notation);
    game.captures.push(taken);
  }
  game.cursor = game.moves.length;
}

function importKind(usePgn) {
  $('fen').hidden = $('fen').disabled = usePgn;
  $('pgn').hidden = $('pgn').disabled = $('import-note').hidden = !usePgn;
  $('pgn-tab').setAttribute('aria-pressed',String(usePgn));
  $('fen-tab').setAttribute('aria-pressed',String(!usePgn));
  $('fen-error').textContent = '';
  $(usePgn ? 'pgn' : 'fen').select();
}
$('fen-tab').onclick = () => importKind(false);
$('pgn-tab').onclick = () => importKind(true);
$('position').onclick = () => {
  if (!state || loading) return;
  $('fen').value = preview?.fen || state.fen;
  $('pgn').value = '';
  $('position-dialog').showModal();
  importKind(false);
};
$('load-position').onsubmit = async e => {
  e.preventDefault();
  const fen = $('fen').value.trim().replace(/\s+/g,' ');
  const usePgn = !$('pgn').disabled, text = $('pgn').value.trim();
  const submit = e.target.querySelector('[type=submit]');
  submit.disabled = true;
  try {
    if (!usePgn && !fen) throw new Error('Enter a FEN.');
    const pos = await position(usePgn ? {pgn:text} : {fen});
    if (!$('position-dialog').open || usePgn === $('pgn').disabled) return;
    study = null;
    loadGame(pos);
    $('position-dialog').close();
    refresh(usePgn ? null : pos);
  } catch (err) { $('fen-error').textContent = err.message; }
  finally { submit.disabled = false; }
};
$('copy-fen').onclick = () => copy($('fen').value,$('copy-fen'));
$('copy-pgn').onclick = () => copy(pgn(),$('copy-pgn'));
$('explain').onclick = () => {
  const c = candidate;
  const description = $('sampling').value === 'distinct' && looks > 1 ? 'distinct replies' : looks === 1 ? 'look' : 'looks';
  $('example').textContent = humanModel() && result?.scanned && c?.reply ?
    `After ${state.moves[c.move]}, one look has ${percent(c.mass)} visibility. With ${looks} ${description}, the estimated chance of missing all near-best replies is ${percent(1-replyStats(c).visible)}.` : '';
  $('math-dialog').showModal();
};
document.querySelectorAll('.close').forEach(b => { b.onclick = () => b.closest('dialog').close(); });
window.addEventListener('keydown', e => {
  if (e.defaultPrevented || document.querySelector('dialog[open]') || e.ctrlKey || e.altKey || e.metaKey) return;
  if (preview && e.key === 'Escape') { returnToGame(); return; }
  if (/^(INPUT|SELECT|TEXTAREA)$/.test(e.target.tagName)) return;
  if (preview) {
    if (['Home','End','ArrowLeft','ArrowRight'].includes(e.key)) e.preventDefault();
    if (e.key === 'Home') explore(0);
    if (e.key === 'End') explore(preview.line.pv.length-1);
    if (e.key === 'ArrowLeft') explore(preview.index-1);
    if (e.key === 'ArrowRight') explore(preview.index+1);
    if (e.key.toLowerCase() === 'f') $('flip').click();
    return;
  }
  if (e.key === 'Escape') { endDrag(); selected = arrow = ''; paintSelection(); }
  if (e.key === 'ArrowLeft') goTo(game.cursor-1);
  if (e.key === 'ArrowRight') goTo(game.cursor+1);
  if (e.key.toLowerCase() === 'f') $('flip').click();
});
if (example) {
  $('new').hidden = true;
  $('my-board').hidden = false;
  game.analysis = true;
  game.fen = example.fen || '';
  document.title = `${example.name} · Parallax`;
  if (example.puzzle) {
    focus = 'b7';
    for (const pc of 'qrbn') {
      const button = document.createElement('button');
      button.innerHTML = piece(pc.toUpperCase()) + names[pc];
      button.onclick = () => { if (guessing()) play(`b7b8${pc}`); };
      $('study-choices').append(button);
    }
  }
} else restore();
renderSettings();
refresh();
