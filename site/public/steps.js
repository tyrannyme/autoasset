// For machines that can't draw the room as it moves: the same turn, drawn ahead and shown step by step.
import { mix, facing, hitBox, calm, phone } from "./hold.js";
import { wide, tall } from "./stills.js";

export function steps(el, look, { signal, onside, film, clock }) {
  const box = document.querySelector(".hero .still"),
    first = box.querySelector("picture"),
    pics = new Map();
  let t = 0,
    from = 0,
    goal = 0,
    began = 0,
    frame = 0,
    seen = 0,
    side = "",
    drag = null,
    peel = null,
    now = first;
  const on = (type, fn, more) => el.addEventListener(type, fn, { signal, ...more });
  const set = () => (phone.matches ? tall : wide);
  const q = () => mix(look().front, look().back, t);

  // a picture joins the page once it has loaded, so nothing ever flashes
  const get = (src) => {
    let pic = pics.get(src);
    if (!pic) {
      pic = Object.assign(new Image(), { alt: "", src });
      pic.hidden = true;
      pics.set(src, pic);
      pic.decode().then(
        () => {
          pic.ready = true;
          box.append(pic);
          wake();
        },
        () => {},
      );
    }
    return pic;
  };
  const pick = () => {
    const s = set(),
      n = s.turn.length + 1,
      at = Math.round(t * n),
      k = film ? film.bar : 0;
    return at <= 0
      ? s.front[k % s.front.length]
      : at >= n
        ? s.back[k % s.back.length]
        : s.turn[at - 1];
  };
  function paint() {
    const pic = get(pick()),
      turned = q(),
      f = facing(turned, look().face);
    if (pic.ready && pic !== now) {
      pic.hidden = false;
      now.hidden = true;
      now = pic;
    }
    if (film) {
      clock.show();
      film.draw(turned, look().at(turned));
    }
    if (f.side !== side) {
      side = f.side;
      onside(side);
    }
    el.dispatchEvent(new CustomEvent("turned", { detail: f }));
  }
  function tick(time) {
    frame = 0;
    if (t !== goal && !drag && !peel) {
      const x = Math.min(1, (time - began) / (950 * Math.abs(goal - from)));
      t = x >= 1 ? goal : from + (goal - from) * x * x * (3 - 2 * x);
    }
    if (time - seen > 45 || t === goal) {
      seen = time;
      paint();
    }
    if (t !== goal || (clock?.playing && clock.seen)) wake();
  }
  const wake = () => {
    if (!frame && !signal.aborted) frame = requestAnimationFrame(tick);
  };
  function land(where) {
    from = t;
    goal = where;
    began = performance.now();
    if (calm.matches) t = goal;
    wake();
  }
  const put = (to) => {
    t = goal = Math.min(1, Math.max(0, to));
    wake();
  };

  const hits = (p) => {
    const r = el.getBoundingClientRect(),
      turned = q();
    return hitBox(
      ((p.clientX - r.left) / r.width) * 2 - 1,
      1 - ((p.clientY - r.top) / r.height) * 2,
      turned,
      look().at(turned),
      look().half.map((x) => x * 1.1),
    );
  };
  on("pointerdown", (e) => {
    if (!e.isPrimary || e.button || e.target.closest("input,a,button") || !hits(e)) return;
    drag = { x: e.clientX, t, way: 0 };
  });
  on(
    "touchstart",
    (e) => {
      if (e.touches.length === 1 && !e.target.closest("input,a,button") && hits(e.touches[0]))
        e.preventDefault();
    },
    { passive: false },
  );
  on("pointermove", (e) => {
    if (!drag) {
      el.style.cursor = hits(e) ? "grab" : "";
      return;
    }
    const by = e.clientX - drag.x;
    if (!drag.way) {
      if (Math.abs(by) < 4) return;
      drag.way = Math.sign(by) * (drag.t < 0.5 ? 1 : -1);
      el.setPointerCapture(e.pointerId);
    }
    put(drag.t + (by * drag.way) / (el.clientWidth * 0.45));
  });
  const drop = () => {
    if (!drag) return;
    const d = drag;
    drag = null;
    if (d.way) land(Math.abs(t - d.t) > 0.15 ? (t > d.t ? 1 : 0) : Math.round(d.t));
  };
  on("pointerup", drop);
  on("pointercancel", drop);
  on("keydown", (e) => {
    if (e.target !== el) return;
    const by = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[e.key];
    if (by) put(t + by / (set().turn.length + 1));
    else if (e.key === "Enter" || e.key === " ") api.flip();
    else if (e.key === "Escape" || e.key === "Home") land(0);
    else return;
    e.preventDefault();
  });
  phone.addEventListener(
    "change",
    () => {
      ahead();
      wake();
    },
    { signal },
  );
  signal.addEventListener("abort", () => cancelAnimationFrame(frame));
  if (film) {
    const size = new ResizeObserver(wake);
    size.observe(el);
    signal.addEventListener("abort", () => size.disconnect());
  }

  const ahead = () => {
    for (const src of [...set().front, ...set().turn, ...set().back]) get(src);
  };
  const tabs = document.querySelectorAll(".corner img");
  const api = {
    flip() {
      land(goal > 0.5 ? 0 : 1);
    },
    peel(p) {
      peel ??= { from: Math.round(t) };
      put(peel.from ? 1 - p : p);
    },
    letgo(p) {
      const a = peel?.from ?? 0;
      peel = null;
      land(p > 0.4 ? 1 - a : a);
    },
    fold(v) {
      tabs[0].hidden = v > 0.73;
      tabs[1].hidden = v <= 0.73;
    },
    nudge() {},
    get side() {
      return side || "front";
    },
    get at() {
      return t;
    },
    get still() {
      return t === goal;
    },
    paint: wake,
    wake,
  };
  paint();
  if (document.readyState === "complete") ahead();
  else addEventListener("load", ahead, { once: true, signal });
  return api;
}
