// The page works without this file. This adds the turning, the copy buttons and the newest downloads.
import { steps } from "./steps.js";
import { look } from "./thing.js";

const $ = (s, e = document) => e.querySelector(s);

// Addresses from the site before this one
const moved = { "#install": "#get", "#agents": "#get" }[location.hash];
if (moved) location.replace(moved);

for (const b of document.querySelectorAll(".how button"))
  b.onclick = async () => {
    const pre = b.previousElementSibling;
    try {
      await navigator.clipboard.writeText(pre.textContent);
      b.textContent = "Copied";
    } catch {
      getSelection().selectAllChildren(pre);
      b.textContent = "Selected";
    }
    setTimeout(() => (b.textContent = "Copy"), 1500);
  };

// The big button gives this computer's own file, and every link moves on with each release.
const agent = navigator.userAgent,
  os = /Windows/.test(agent)
    ? "windows"
    : /Linux/.test(agent) && !/Android/.test(agent)
      ? "linux"
      : "";
const files = { windows: /windows.*\.zip$/, linux: /linux.*\.tar\.gz$/ };
const offer = () => {
  if (os) $(".download").href = $(`[data-os=${os}]`).href;
};
offer();
async function newest() {
  const r = await fetch("https://api.github.com/repos/tyrannyme/autoasset/releases/latest");
  if (!r.ok) return;
  const { assets } = await r.json();
  for (const [name, file] of Object.entries(files)) {
    const found = assets.find((a) => file.test(a.name));
    if (found) $(`[data-os=${name}]`).href = found.browser_download_url;
  }
  offer();
}

const el = $(".hold");
const FACTS =
  "Block Crate, from the pack Cube World. glTF, FBX, OBJ and Blend. 324 triangles. CC0. Two copies: GameAssets/Cube World and Downloads/Cube World.zip.";
const onside = (side) => {
  if (side === "back") $(".vh").textContent = FACTS;
};

// The bent plate is the handle. Click it, or pull its corner, and the thing turns over with it.
const REST = 0.46;
function corner(h, signal) {
  const b = $(".corner"),
    text = $("span", b),
    on = (type, fn) => b.addEventListener(type, fn, { signal });
  let pull = null,
    turned = 0;
  const rest = () => h.fold(REST + (1 - REST) * turned);
  el.addEventListener(
    "turned",
    (e) => {
      turned = e.detail.t;
      if (!pull?.moved) rest();
      const word = e.detail.side === "back" ? "Turn it back" : "Turn it over";
      if (text.textContent !== word) text.textContent = word;
    },
    { signal },
  );
  on("pointerdown", (e) => {
    if (e.button) return;
    pull = { x: e.clientX, y: e.clientY, way: h.side === "back" ? -1 : 1, by: 0 };
    b.setPointerCapture(e.pointerId);
  });
  on("pointermove", (e) => {
    if (!pull) return;
    const d = (pull.x - e.clientX + pull.y - e.clientY) / 2,
      side = b.clientWidth - 16;
    if (!pull.moved && Math.abs(d) < 4) return;
    pull.moved = true;
    h.fold(Math.max(0.2, Math.min(1.12, (pull.way > 0 ? REST : 1) + d / side)));
    pull.by = Math.min(1, Math.max(0, ((pull.way * d) / side / (1 - REST)) * 0.8));
    h.peel(pull.by);
  });
  const end = () => {
    if (!pull) return;
    const p = pull;
    pull = null;
    if (p.moved) {
      h.letgo(p.by);
      b.dataset.skip = 1;
      setTimeout(() => delete b.dataset.skip, 60);
    }
  };
  on("pointerup", end);
  on("pointercancel", end);
  on("click", () => {
    if (!b.dataset.skip) h.flip();
  });
  rest();
  h.paint();
  setTimeout(() => {
    if (!signal.aborted) h.nudge();
  }, 1100);
  el.held = h;
}

let life;
// Too slow, or no 3D at all: the drawn pictures take over.
function plain() {
  life?.abort();
  life = new AbortController();
  const { signal } = life;
  document.body.classList.remove("lit");
  document.body.classList.add("flat");
  $(".below").classList.remove("lit");
  const h = steps(el, look, { signal, onside });
  corner(h, signal);
}

// Is there a graphics card behind WebGL here?
function card() {
  const gl = document
    .createElement("canvas")
    .getContext("webgl2", { failIfMajorPerformanceCaveat: true });
  gl?.getExtension("WEBGL_lose_context")?.loseContext();
  return !!gl;
}
async function live() {
  life = new AbortController();
  const { signal } = life;
  const room = await import("./room.js"),
    tired = () => {
      if (!signal.aborted) plain();
    };
  const h = await room.hero(el, { signal, onside, tired });
  if (signal.aborted) return;
  if (!h) {
    plain();
    return;
  }
  document.body.classList.add("lit");
  corner(h, signal);
  // the lower deck is built once the first view is done, or as soon as you scroll
  let begun = false;
  const begin = () => {
    if (begun || signal.aborted) return;
    begun = true;
    near.disconnect();
    clearTimeout(soon);
    room.lower(signal).catch(() => {});
  };
  const near = new IntersectionObserver(([e]) => {
      if (e.isIntersecting && scrollY > 0) begin();
    }),
    soon = setTimeout(begin, 4000);
  near.observe($(".below"));
  signal.addEventListener("abort", () => {
    near.disconnect();
    clearTimeout(soon);
  });
}
if (card()) live().catch(plain);
else plain();
// Ask for the newest release once somebody is really here.
const signs = ["pointermove", "pointerdown", "keydown", "scroll"],
  ask = () => {
    for (const s of signs) removeEventListener(s, ask);
    newest().catch(() => {});
  };
for (const s of signs) addEventListener(s, ask, { passive: true });
