"use strict";
const $ = (id) => document.getElementById(id);
const START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
const sid = Math.random().toString(36).slice(2);
const VALUE = { P: 1, N: 3, B: 3, R: 5, Q: 9, K: 0 };

const game = { fen: START, moves: [], view: 0, evals: {} }; // evals[ply] = white's expected score
let state = null, flipped = false, selected = null, searching = 0, analysing = false, best = null, engineName = "OmniScient";
const board = $("board"), arrows = board.querySelector(".arrows");
const pieces = new Map(); // square -> element

const post = (url, body) => fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ sid, ...body }) });
const sqXY = (s) => { const f = s.charCodeAt(0) - 97, r = 8 - s[1]; return flipped ? [7 - f, 7 - r] : [f, r]; };
const place = (el, s) => { const [x, y] = sqXY(s); el.style.transform = `translate(${x * 100}%, ${y * 100}%)`; };
const live = () => game.view === game.moves.length;
const myTurn = () => state && state.result === "*" && live() && (analysing || $("color").value === "n" || $("color").value === state.turn);

function parseFen(fen) {
  const out = {};
  fen.split(" ")[0].split("/").forEach((row, r) => {
    let f = 0;
    for (const c of row) {
      if (c > "0" && c < "9") f += +c;
      else out["abcdefgh"[f++] + (8 - r)] = (c < "a" ? "w" : "b") + c.toUpperCase();
    }
  });
  return out;
}

function render() {
  const want = parseFen(state.fen), gone = [], fresh = [];
  for (const [s, el] of pieces) if (want[s] !== el.dataset.p) gone.push([s, el]);
  for (const s in want) if (!pieces.has(s) || pieces.get(s).dataset.p !== want[s]) fresh.push(s);
  // Reuse elements of the same piece so that moves animate.
  for (const [s] of gone) pieces.delete(s);
  for (const s of fresh) {
    const i = gone.findIndex(([, el]) => el.dataset.p === want[s]);
    let el;
    if (i >= 0) el = gone.splice(i, 1)[0][1];
    else {
      el = document.createElement("div");
      el.className = "piece";
      el.dataset.p = want[s];
      el.innerHTML = `<img src="pieces/${want[s]}.svg" alt="">`;
      board.append(el);
    }
    pieces.set(s, el);
  }
  for (const [, el] of gone) el.remove();
  for (const [s, el] of pieces) { el.dataset.s = s; place(el, s); }
  marks();
  sides(want);
  moveList();
  graph();
  $("fen").value = state.fen;
  $("fen").classList.remove("bad");
}

function marks() {
  board.querySelectorAll(".sq, .coord").forEach((e) => e.remove());
  const add = (s, cls) => { const e = document.createElement("div"); e.className = "sq " + cls; place(e, s); board.prepend(e); };
  const last = state.moves.at(-1);
  if (last) { add(last.uci.slice(0, 2), "last"); add(last.uci.slice(2, 4), "last"); }
  if (state.check) for (const [s, el] of pieces) if (el.dataset.p === state.turn + "K") add(s, "check");
  if (selected) {
    add(selected, "sel");
    for (const t of new Set(state.legal.filter((m) => m.startsWith(selected)).map((m) => m.slice(2, 4)))) add(t, pieces.has(t) ? "ring" : "dot");
  }
  for (let i = 0; i < 8; i++) {
    const f = document.createElement("span"), r = document.createElement("span");
    f.className = r.className = "coord";
    f.textContent = "abcdefgh"[flipped ? 7 - i : i];
    r.textContent = flipped ? i + 1 : 8 - i;
    f.style.cssText = `left:${i * 12.5 + 10.6}%;bottom:.7%;color:var(--${i % 2 ? "dark" : "light"})`;
    r.style.cssText = `left:.6%;top:${i * 12.5 + 0.8}%;color:var(--${i % 2 ? "light" : "dark"})`;
    board.append(f, r);
  }
  arrows.innerHTML = "";
  if (best && live()) {
    const [a, b] = [sqXY(best.slice(0, 2)), sqXY(best.slice(2, 4))].map(([x, y]) => [x * 100 + 50, y * 100 + 50]);
    const L = Math.hypot(b[0] - a[0], b[1] - a[1]), ux = (b[0] - a[0]) / L, uy = (b[1] - a[1]) / L;
    const p = (d, w) => `${a[0] + ux * d - uy * w},${a[1] + uy * d + ux * w}`;
    arrows.innerHTML = `<polygon fill="#d2ad62" fill-opacity=".82" points="${p(28, 9)} ${p(L - 34, 9)} ${p(L - 34, 24)} ${p(L + 4, 0)} ${p(L - 34, -24)} ${p(L - 34, -9)} ${p(28, -9)}"/>`;
  }
}

function sides(pos) {
  const n = { w: {}, b: {} }, full = { P: 8, N: 2, B: 2, R: 2, Q: 1 };
  for (const s in pos) n[pos[s][0]][pos[s][1]] = (n[pos[s][0]][pos[s][1]] || 0) + 1;
  const sum = (c) => Object.entries(n[c]).reduce((t, [p, k]) => t + VALUE[p] * k, 0), diff = sum("w") - sum("b");
  const human = $("color").value;
  for (const [id, c] of [["top-side", flipped ? "w" : "b"], ["bottom-side", flipped ? "b" : "w"]]) {
    const el = $(id), other = c === "w" ? "b" : "w";
    el.querySelector(".who").textContent = human === "n" ? (c === "w" ? "White" : "Black") : human === c ? "You" : engineName;
    el.classList.toggle("to-move", state.turn === c && state.result === "*");
    let h = "";
    for (const p of "PNBRQ") for (let i = n[other][p] || 0; i < full[p]; i++) h += `<img src="pieces/${other}${p}.svg" alt="">`;
    const adv = c === "w" ? diff : -diff;
    el.querySelector(".taken").innerHTML = h + (adv > 0 ? `<b>+${adv}</b>` : "");
  }
}

function moveList() {
  const ol = $("moves"), sans = game.sans || [], first = game.fen.split(" ")[1] === "b" ? 1 : 0, start = +game.fen.split(" ")[5] || 1;
  ol.innerHTML = "";
  sans.forEach((san, i) => {
    const k = i + first;
    if (k % 2 === 0 || i === 0) ol.insertAdjacentHTML("beforeend", `<li class="n">${start + (k >> 1)}.</li>` + (k % 2 ? "<li></li>" : ""));
    const li = document.createElement("li"), b = document.createElement("button");
    b.textContent = san;
    if (i + 1 === game.view) b.className = "now";
    b.onclick = () => goTo(i + 1);
    li.append(b);
    ol.append(li);
  });
  if (live() && state.result !== "*") ol.insertAdjacentHTML("beforeend", `<li class="end">${state.result.replace("1/2-1/2", "½–½")} · ${state.reason}</li>`);
  const now = ol.querySelector(".now");
  if (now) now.scrollIntoView({ block: "nearest" });
}

function graph() {
  const n = Math.max(game.moves.length, 20), pts = Object.keys(game.evals).map(Number).filter((k) => k <= game.moves.length).sort((a, b) => a - b);
  const y = (v) => (48 - v * 48).toFixed(1), x = (k) => ((k / n) * 300).toFixed(1);
  let d = "";
  if (pts.length) d = `<path fill="#d9cfb9" d="M${x(pts[0])},48 ${pts.map((k) => `L${x(k)},${y(game.evals[k])}`).join(" ")} L${x(pts.at(-1))},48Z"/>`;
  $("graph").innerHTML = d + `<path stroke="#d2ad62" stroke-opacity=".6" vector-effect="non-scaling-stroke" d="M0,24H300"/>`;
}

function showEval(info, turn, ply) {
  const s = info.score, sign = turn === "w" ? 1 : -1;
  let text, white;
  if (s.type === "mate") { text = (s.value * sign > 0 ? "" : "−") + "M" + Math.abs(s.value); white = s.value * sign > 0 ? 1 : 0; }
  else {
    const v = (s.value * sign) / 100;
    text = (v > 0 ? "+" : v < 0 ? "−" : "") + Math.abs(v).toFixed(2);
    const w = info.wdl ? (info.wdl[0] + info.wdl[1] / 2) / 1000 : 0.5;
    white = turn === "w" ? w : 1 - w;
  }
  game.evals[ply] = white;
  $("score").textContent = text;
  const bar = $("evalbar"), num = bar.querySelector(".num");
  bar.classList.toggle("flip", flipped);
  bar.querySelector(".fill").style.height = Math.min(97, Math.max(3, white * 100)) + "%";
  num.textContent = s.type === "mate" ? "M" + Math.abs(s.value) : Math.abs(s.value / 100).toFixed(1);
  num.classList.toggle("top", white < 0.5);
}

const compact = (n) => (n >= 1e9 ? (n / 1e9).toFixed(2) + "G" : n >= 1e6 ? (n / 1e6).toFixed(2) + "M" : n >= 1e3 ? (n / 1e3).toFixed(0) + "k" : String(n));

async function search(movetime, play) {
  const token = ++searching, ply = game.view, turn = state.turn, elo = play ? +$("elo").value : 0;
  $("status").textContent = play ? "Thinking" : "Analysing";
  let res;
  try { res = await post("/api/go", { fen: game.fen, moves: game.moves.slice(0, ply), movetime, elo }); } catch { return fail(); }
  if (!res.ok) return fail();
  const rd = res.body.getReader(), dec = new TextDecoder();
  let buf = "";
  for (;;) {
    const { value, done } = await rd.read();
    if (done) break;
    buf += dec.decode(value, { stream: true });
    let i;
    while ((i = buf.indexOf("\n")) >= 0) {
      const m = JSON.parse(buf.slice(0, i));
      buf = buf.slice(i + 1);
      if (token !== searching) continue;
      if (m.bestmove) {
        if (play) return m.bestmove[0] === "(" ? null : makeMove(m.bestmove);
        $("status").textContent = "Analysis complete";
        return;
      }
      showEval(m, turn, ply);
      $("best").textContent = m.san[0] || "–";
      $("depth").textContent = `${m.depth}/${m.seldepth}`;
      $("nodes").textContent = compact(m.nodes);
      $("nps").textContent = compact(m.nps);
      $("pv").innerHTML = m.san.map((x, k) => (k ? x : `<b>${x}</b>`)).join(" ");
      if (!play) { best = m.pv[0]; marks(); }
      graph();
    }
  }
}
function fail() { $("status").textContent = "Engine not reachable. Restart gui/server.py and reload."; }

async function refresh() {
  const res = await post("/api/state", { fen: game.fen, moves: game.moves.slice(0, game.view) }).catch(() => null);
  if (!res) return fail(), false;
  const s = await res.json();
  if (!res.ok) return false;
  state = s;
  engineName = s.engine;
  if (live()) game.sans = s.moves.map((m) => m.san);
  best = null;
  selected = null;
  render();
  think();
  return true;
}

function think() {
  searching++;
  if (state.result !== "*") {
    $("status").textContent = state.reason[0].toUpperCase() + state.reason.slice(1);
    const w = { "1-0": 1, "0-1": 0 }[state.result] ?? 0.5, bar = $("evalbar");
    $("score").textContent = state.result.replace("1/2-1/2", "½–½").replace("-", "–");
    bar.querySelector(".fill").style.height = w * 100 + "%";
    bar.querySelector(".num").textContent = "";
    if (live()) { game.evals[game.view] = w; graph(); }
    return;
  }
  if (analysing) return search(60000, false);
  if (!live()) { $("status").textContent = "Reviewing"; post("/api/stop", {}); return; }
  if (!myTurn()) return search(+$("time").value, true);
  post("/api/stop", {});
  $("status").textContent = state.check ? "Check. Your move" : "Your move";
}

function goTo(ply) { game.view = Math.min(Math.max(ply, 0), game.moves.length); return refresh(); }

function makeMove(uci) {
  game.moves = game.moves.slice(0, game.view);
  for (const k in game.evals) if (+k > game.view) delete game.evals[k];
  game.moves.push(uci);
  game.view++;
  return refresh();
}

function tryMove(from, to) {
  const c = state.legal.filter((m) => m.startsWith(from + to));
  if (!c.length) return false;
  if (c.length === 1) return makeMove(c[0]), true;
  const dlg = $("promo");
  dlg.innerHTML = "";
  for (const p of "qrbn") {
    const b = document.createElement("button");
    b.innerHTML = `<img src="pieces/${state.turn}${p.toUpperCase()}.svg" alt="${{ q: "Queen", r: "Rook", b: "Bishop", n: "Knight" }[p]}" width="64" height="64">`;
    b.onclick = () => { dlg.close(); makeMove(from + to + p); };
    dlg.append(b);
  }
  dlg.showModal();
  return true;
}

function squareAt(e) {
  const r = board.getBoundingClientRect();
  let x = Math.floor(((e.clientX - r.left) / r.width) * 8), y = Math.floor(((e.clientY - r.top) / r.height) * 8);
  if (x < 0 || y < 0 || x > 7 || y > 7) return null;
  if (flipped) { x = 7 - x; y = 7 - y; }
  return "abcdefgh"[x] + (8 - y);
}
let drag = null;
board.addEventListener("pointerdown", (e) => {
  if (!myTurn()) return;
  const s = squareAt(e), el = pieces.get(s);
  if (selected && selected !== s && tryMove(selected, s)) return;
  if (el && el.dataset.p[0] === state.turn) {
    drag = { el, s, again: selected === s };
    selected = s;
    board.setPointerCapture(e.pointerId);
  } else selected = null;
  marks();
});
board.addEventListener("pointermove", (e) => {
  if (!drag) return;
  const r = board.getBoundingClientRect(), w = r.width / 8;
  drag.el.classList.add("drag");
  drag.el.style.transform = `translate(${e.clientX - r.left - w / 2}px, ${e.clientY - r.top - w / 2}px)`;
});
const drop = (e) => {
  if (!drag) return;
  const { el, s, again } = drag, t = squareAt(e);
  drag = null;
  el.classList.remove("drag");
  if (t && t !== s && tryMove(s, t)) return;
  place(el, s);
  if (t === s && again) { selected = null; marks(); }
};
board.addEventListener("pointerup", drop);
board.addEventListener("pointercancel", drop);

function newGame(fen = START) {
  Object.assign(game, { fen, moves: [], view: 0, evals: {}, sans: [] });
  if (!analysing && $("color").value !== "n") flipped = $("color").value === "b";
  $("evalbar").classList.toggle("flip", flipped);
  for (const id of ["best", "depth", "nodes", "nps"]) $(id).textContent = "–";
  $("pv").textContent = "";
  $("score").textContent = "0.00";
  return refresh();
}
$("new").onclick = () => newGame();
$("color").onchange = () => { if ($("color").value !== "n") flipped = $("color").value === "b"; $("evalbar").classList.toggle("flip", flipped); refresh(); };
$("flip").onclick = () => { flipped = !flipped; $("evalbar").classList.toggle("flip", flipped); render(); };
$("undo").onclick = () => {
  if (!game.moves.length) return;
  const n = !analysing && $("color").value !== "n" && myTurn() ? 2 : 1;
  game.moves = game.moves.slice(0, Math.max(0, game.moves.length - n));
  game.sans = game.sans.slice(0, game.moves.length);
  game.view = game.moves.length;
  refresh();
};
$("analyse").onclick = () => { analysing = !analysing; $("analyse").setAttribute("aria-pressed", analysing); best = null; marks(); post("/api/stop", {}).then(think); };
$("fenform").onsubmit = async (e) => {
  e.preventDefault();
  const fen = $("fen").value.trim(), old = { ...game };
  if (!(await newGame(fen))) { Object.assign(game, old); $("fen").classList.add("bad"); $("status").textContent = "That FEN is not a legal position"; }
};
document.addEventListener("keydown", (e) => {
  if (/INPUT|SELECT/.test(e.target.tagName)) return;
  const to = { ArrowLeft: game.view - 1, ArrowRight: game.view + 1, Home: 0, End: game.moves.length }[e.key];
  if (to !== undefined) { e.preventDefault(); goTo(to); }
});
newGame();
