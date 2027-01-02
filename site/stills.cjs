// Draws the pictures in public/art/v2/ that stand in for the live room: the two sides of the thing, the turn between
// them, the deck below, and the plate you turn it with. Serve public/ somewhere, then:
//   PLAYWRIGHT=<path to playwright> node stills.cjs http://127.0.0.1:8000
// public/art/v2/ is cached for a year. When a file in it changes, start a v3 folder, here and in the page. v1/share.jpg stays where posts know it.
const fs = require("node:fs");
const path = require("node:path");
const { chromium } = require(process.env.PLAYWRIGHT || "playwright");

const url = process.argv[2];
const out = path.join(__dirname, "public/art/v2");
const STEPS = 18;
// How much of the room each picture shows, in widths of the square around the thing: left, right, up, down
const views = {
  wide: { front: [1.05, 1.05, 0.38, 0.64], below: [1.36, 0.92, 0.62, 0.8], size: 960, step: 560 },
  tall: { front: [0.42, 0.42, 0.66, 1.02], below: [0.34, 0.9, 2.05, 0.95], size: 1080, step: 700 },
};
const screens = {
  wide: { viewport: { width: 1440, height: 900 } },
  tall: { viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true },
};

async function draw(name) {
  const browser = await chromium.launch({
    executablePath: process.env.CHROME,
    args: ["--use-angle=vulkan", "--enable-gpu", "--ignore-gpu-blocklist"],
  });
  const page = await browser.newPage({ ...screens[name], reducedMotion: "reduce" });
  await page.goto(url);
  const files = await page.evaluate(
    async ({ view, steps }) => {
      const room = await import("/room.js");
      const thing = await import("/thing.js");
      const { mix, facing } = await import("/hold.js");
      const files = {};
      const shoot = async (file, [left, right, up, down], side, parts, prepare, quality) => {
        const canvas = document.createElement("canvas");
        const s = room.build(canvas, parts, 1);
        s.fit((left + right) * side, (up + down) * side, left * side, up * side, side);
        prepare(s);
        for (let i = 0; i < 24; i += 1) s.draw(i ? 1 : 0);
        const blob = await new Promise((done) => canvas.toBlob(done, "image/webp", quality));
        s.end();
        files[file] = Array.from(new Uint8Array(await blob.arrayBuffer()));
      };
      const { front, back, face } = thing.look();
      const at = (t) => (s) => {
        const q = mix(front, back, t);
        s.light = facing(q, face).t;
        room.set(s, q);
      };
      await document.fonts.load('700 40px "Instrument Sans"');
      await shoot("front", view.front, view.size, await room.upper(), at(0), 0.8);
      await shoot("back", view.front, view.size, await room.upper(), at(1), 0.8);
      for (let i = 1; i < steps; i += 1)
        await shoot(`turn-${i}`, view.front, view.step, await room.upper(), at(i / steps), 0.7);
      await shoot(
        "below",
        view.below,
        view.size,
        await room.made(),
        (s) => room.set(s, thing.lower.front),
        0.8,
      );
      return files;
    },
    { view: views[name], steps: STEPS },
  );
  for (const [file, bytes] of Object.entries(files))
    fs.writeFileSync(path.join(out, `${file}-${name}.webp`), Buffer.from(bytes));
  await browser.close();
}

// The plate is drawn in the live room, with and without it, and only what differs is kept: the plate and its shadow.
async function plate() {
  const browser = await chromium.launch({
    executablePath: process.env.CHROME,
    args: ["--use-angle=vulkan", "--enable-gpu", "--ignore-gpu-blocklist"],
  });
  const page = await browser.newPage({
    ...screens.wide,
    deviceScaleFactor: 2,
    reducedMotion: "reduce",
  });
  await page.goto(url);
  await page.waitForSelector("body.lit");
  await page.addStyleTag({ content: ".corner span,.words,.play{visibility:hidden}" });
  const box = await page.locator(".corner").boundingBox();
  const side = box.width - 16;
  const clip = {
    x: box.x + box.width / 2 - side * 0.8,
    y: box.y + box.height - side * 1.48,
    width: side * 1.6,
    height: side * 1.6,
  };
  const shoot = async (hidden) => {
    await page.evaluate((hide) => {
      const { held } = document.querySelector(".hold");
      held.room.things.name.hidden = true;
      held.room.things.plate.hidden = hide;
      held.paint();
    }, hidden);
    await page.waitForTimeout(1500);
    return (await page.screenshot({ clip })).toString("base64");
  };
  for (const name of ["plate-rest", "plate-folded"]) {
    const pair = [await shoot(false), await shoot(true)];
    const bytes = await page.evaluate(async (shots) => {
      const [there, gone] = await Promise.all(
        shots.map(async (png) => {
          const image = new Image();
          image.src = `data:image/png;base64,${png}`;
          await image.decode();
          const canvas = Object.assign(document.createElement("canvas"), {
            width: image.width,
            height: image.height,
          });
          const context = canvas.getContext("2d");
          context.drawImage(image, 0, 0);
          return { canvas, context, pixels: context.getImageData(0, 0, image.width, image.height) };
        }),
      );
      const a = there.pixels.data;
      const b = gone.pixels.data;
      for (let i = 0; i < a.length; i += 4) {
        const brighter = Math.max(a[i] - b[i], a[i + 1] - b[i + 1], a[i + 2] - b[i + 2]);
        if (brighter > 2) a[i + 3] = Math.min(255, brighter * 9);
        else {
          // a shadow: black, as strong as it darkens the floor
          const kept = (a[i] + a[i + 1] + a[i + 2]) / Math.max(1, b[i] + b[i + 1] + b[i + 2]);
          a[i] = a[i + 1] = a[i + 2] = 0;
          a[i + 3] = Math.max(0, Math.min(255, (1 - kept) * 255 - 4));
        }
      }
      there.context.putImageData(there.pixels, 0, 0);
      const blob = await new Promise((done) => there.canvas.toBlob(done, "image/webp", 0.85));
      return Array.from(new Uint8Array(await blob.arrayBuffer()));
    }, pair);
    fs.writeFileSync(path.join(out, `${name}.webp`), Buffer.from(bytes));
    await page.evaluate(() => document.querySelector(".hold").held.flip());
  }
  await browser.close();
}

Promise.all([draw("wide"), draw("tall"), plate()]);
