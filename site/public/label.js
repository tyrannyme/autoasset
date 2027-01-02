// The plate on the crate. Every number comes from the file itself or from Autoasset's own output.
const at = (g, text, x, y, size, weight = 600, space = -0.02) => {
  g.font = `${weight} ${size}px "Instrument Sans"`;
  if ("letterSpacing" in g) g.letterSpacing = size * space + "px";
  g.fillText(text, x, y);
};

// Code 128: the crate's real ID, which any barcode scanner can read.
const BARS =
  "212222222122222221121223121322131222122213122312132212221213221312231212112232122132122231113222123122123221223211221132221231213212223112312131311222321122321221312212322112322211212123212321232121111323131123131321112313132113132311211313231113231311112133112331132131113123113321133121313121211331231131213113213311213131311123311321331121312113312311332111314111221411431111111224111422121124121421141122141221112214112412122114122411142112142211241211221114413111241112134111111242121142121241114212124112124211411212421112421211212141214121412121111143111341131141114113114311411113411311113141114131311141411131211412211214211232233111".slice(
    0,
    107 * 6,
  );
function code128(text) {
  const ids = [104, ...[...text].map((c) => c.charCodeAt() - 32)];
  ids.push(ids.reduce((a, v, i) => a + v * (i || 1), 0) % 103, 106);
  return ids.map((i) => BARS.slice(i * 6, i * 6 + 6)).join("") + "2";
}

// The plate screwed to the crate.
export function shipping() {
  const W = 1240,
    H = 1000,
    c = document.createElement("canvas");
  c.width = W;
  c.height = H;
  const g = c.getContext("2d"),
    L = 74,
    ink = "#f4f4f6",
    quiet = "#a4a5ad";
  g.fillStyle = "#17181b";
  g.fillRect(0, 0, W, H);
  g.fillStyle = ink;
  at(g, "Block Crate", L - 6, 186, 168, 700, -0.045);
  g.fillStyle = "#EBA04A";
  g.fillRect(L, 236, W - 2 * L, 8);
  const row = (y, k, v) => {
    g.fillStyle = quiet;
    at(g, k, L, y, 54, 550);
    g.fillStyle = ink;
    at(g, v, L + 272, y, 54, 650);
  };
  row(326, "Pack", "Cube World, Aug 2023");
  row(402, "Formats", "glTF, FBX, OBJ, Blend");
  row(478, "Triangles", "324");
  row(554, "License", "CC0");
  g.fillStyle = "#44464d";
  g.fillRect(L, 596, W - 2 * L, 5);
  row(674, "2 copies", "GameAssets/Cube World");
  row(746, "", "Downloads/Cube World.zip");
  // the code stands on a light field, so a scanner can read it
  g.fillStyle = "#ececef";
  g.beginPath();
  g.roundRect(L, 790, W - 2 * L, 146, 8);
  g.fill();
  g.fillStyle = "#0b0b0d";
  const bars = code128("6ehtfbbjhm5zc5b3");
  let x = L + 36;
  const u = (W - 2 * L - 72) / [...bars].reduce((a, n) => a + +n, 0);
  [...bars].forEach((n, i) => {
    if (i % 2 === 0) g.fillRect(x, 806, n * u, 114);
    x += n * u;
  });
  return c;
}
