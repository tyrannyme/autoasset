// The crate, and how it stands in the room.
import { about, turn } from "./hold.js";

const Y = [0, 1, 0];
const linear = (hex) => [1, 3, 5].map((i) => (parseInt(hex.slice(i, i + 2), 16) / 255) ** 2.2);
export const FLOOR = -0.647;
export const LIGHT = { tint: linear("#ff9a35"), strength: 0.72 };
export const PLATE = "#eba04a";
const B = 0.647;
const pose = {
  front: about(Y, -0.62),
  back: about(Y, Math.PI - 0.34),
  face: [0, 0, -1],
  half: [0.66, 0.66, 0.66],
  at: (q) => [
    0,
    FLOOR +
      B *
        [
          [1, 0, 0],
          [0, 1, 0],
          [0, 0, 1],
        ].reduce((a, v) => a + Math.abs(turn(q, v)[1]), 0) +
      0.004,
    0,
  ],
};
export const look = () => pose;
export const lower = { ...pose, front: about(Y, -0.5) };
