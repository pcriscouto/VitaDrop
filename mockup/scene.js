// Original pixel landscape, rendered once at its native pixel grid.
function landscape() {
  const c = document.createElement("canvas"),
    g = c.getContext("2d");
  c.width = 420;
  c.height = 236;
  let seed = 140;
  const rand = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  function rect(x, y, w, h, col) {
    g.fillStyle = col;
    g.fillRect(Math.floor(x), Math.floor(y), Math.ceil(w), Math.ceil(h));
  }
  function grad(y, h, ...colors) {
    const a = g.createLinearGradient(0, y, 0, y + h);
    colors.forEach((v, i) => a.addColorStop(i / (colors.length - 1), v));
    rect(0, y, 420, h, a);
  }
  grad(0, 166, "#081235", "#10337a", "#146ab7", "#25c8de", "#a5ffed");
  for (let i = 0; i < 400; i++) {
    let x = rand() * 420,
      y = rand() * 131;
    rect(x, y, 1, 1, rand() < 0.7 ? "#a3ebff80" : "#ecffff");
    if (i % 22 == 0) {
      rect(x - 1, y, 3, 1, "#c3ffff99");
      rect(x, y - 1, 1, 3, "#c3ffff99");
    }
  }
  const glow = g.createRadialGradient(297, 80, 24, 297, 80, 95);
  glow.addColorStop(0, "#5ffbffab");
  glow.addColorStop(1, "#60faff00");
  rect(0, 0, 420, 170, glow);
  for (let y = -32; y <= 32; y++) {
    let w = Math.round(Math.sqrt(1050 - y * y));
    rect(297 - w, 80 + y, w * 2, 1, y < 12 ? "#e4ffff" : "#bcfffb");
  }
  for (const [x, y, n] of [
    [221, 57, 22],
    [372, 31, 13],
    [132, 68, 10],
  ]) {
    for (let i = 0; i < n; i++)
      rect(x + i, y - i * 0.55, 2, 1, "rgba(206,255,255," + (1 - i / n) + ")");
  }
  for (let i = 0; i < 44; i++) {
    const x = rand() * 450 - 20,
      y = 55 + rand() * 85;
    if (y < 94 && Math.abs(x - 300) < 72) continue;
    for (let j = 0; j < 11; j++) {
      const a = rand() * 47,
        b = rand() * 9 * Math.sin(a / 15);
      rect(x + a, y - b, rand() * 20 + 4, b + 1, "#78faff24");
    }
    rect(x - 10, y + 1, 65, 1, "#bcfbff55");
  }
  function pine(x, y, h, col) {
    rect(x, y - h, 1, h, col);
    for (let j = 2; j < h * 0.91; j++) {
      let w = Math.floor(
        ((j % Math.ceil(h / 5)) * 0.36 + j * 0.12) * (0.6 + rand() * 0.6),
      );
      rect(x - w, y - h + j, 2 * w + 1, 1, col);
    }
  }
  function ridge(pts, col, light, t) {
    let k = 1,
      noise = 0,
      heights = [];
    for (let x = 0; x < 420; x++) {
      if (x > pts[k][0]) k++;
      let [a, b] = pts[k - 1],
        [d, e] = pts[k];
      noise = noise * 0.85 + rand() * 2.6 - 1.3;
      let y = Math.floor(b + ((e - b) * (x - a)) / (d - a) + noise);
      heights.push(y);
      rect(x, y, 1, 168 - y, col);
      if (t && rand() < 0.67) pine(x, y + 1, rand() * t + 2, col);
    }
    if (light)
      heights.forEach((y, x) => {
        let l = Math.min(
          23,
          Math.max(0, heights[Math.max(x - 10, 0)] - y) * 1.2 + rand() * 3,
        );
        for (let i = 0; i < l; i++)
          if (rand() > 0.12) rect(x - i * 0.65, y + i, 2, 1, light);
      });
  }
  ridge(
    [
      [0, 124],
      [155, 95],
      [210, 132],
      [253, 95],
      [278, 121],
      [292, 112],
      [335, 139],
      [380, 84],
      [420, 112],
    ],
    "#228bc0",
    "#74e4ed",
    0,
  );
  ridge(
    [
      [0, 82],
      [105, 121],
      [175, 76],
      [248, 140],
      [267, 127],
      [284, 144],
      [326, 122],
      [338, 131],
      [393, 65],
      [420, 93],
    ],
    "#15589d",
    "#359eda",
    0,
  );
  ridge(
    [
      [0, 90],
      [160, 112],
      [195, 105],
      [265, 153],
      [299, 157],
      [380, 118],
      [420, 90],
    ],
    "#123e80",
    null,
    7,
  );
  ridge(
    [
      [0, 110],
      [158, 125],
      [227, 154],
      [268, 165],
      [315, 161],
      [395, 130],
      [420, 120],
    ],
    "#0a2757",
    null,
    13,
  );
  grad(166, 70, "#2dbbdb", "#1758a1", "#071641");
  for (let i = 0; i < 950; i++) {
    let x = rand() * 420,
      y = rand() * 67;
    rect(
      x,
      166 + y,
      1 + rand() * 14,
      1,
      Math.abs(x - 292) < rand() * 40
        ? "#9efffbd9"
        : rand() < 0.5
          ? "#091e666b"
          : "#46efff46",
    );
  }
  for (let x = 0; x < 420; x++) {
    let y = 190 - Math.max(0, 240 - x) * 0.47 + Math.sin(x / 15) * 3;
    if (x < 238) {
      rect(x, y, 1, 236 - y, "#061839");
      if (rand() < 0.3) pine(x, y, rand() * 42, "#061839");
    }
    if (x > 350) {
      rect(x, 184 - (x - 350) * 0.4, 1, 100, "#061535");
      if (rand() < 0.42) pine(x, 185 - (x - 350) * 0.4, rand() * 48, "#061535");
    }
  }
  for (const [x, h] of [
    [198, 115],
    [222, 80],
    [232, 57],
    [411, 143],
    [392, 104],
    [373, 68],
    [356, 46],
  ])
    pine(x, 209, h, "#040f26");
  for (let x = 0; x < 420; x++) {
    let y = 202 + Math.sin(x * 0.05) * 7 + rand() * 3;
    if (x >= 343 && x < 353) y += 10;
    if (x > 353) y -= Math.floor((x - 353) * 0.51);
    rect(x, y, 1, 240 - y, "#040c20");
    rect(x, y, 1, rand() * 3, "#187a9c");
  }
  // Lone hiker and windblown scarf
  let X = 318,
    Y = 199;
  [
    "   bbbb ",
    "  bbbbbc",
    "  bbbbbc",
    "  bbbbb ",
    "   bbb  ",
    "  rrrrr ",
    " gbbbbc ",
    "ggbbbbbc",
    "ggbbbbbc",
    "ggbbbb c",
    " bbbbb  ",
    "  bbbb  ",
    "  bb bb ",
    "  bb bb ",
    " bb  bbb",
  ].forEach((row, j) =>
    [...row].forEach((p, i) => {
      if (p != " ")
        rect(
          X + i * 1.4,
          Y - 21 + j * 1.4,
          2,
          2,
          { b: "#040921", r: "#ff593c", c: "#78faff", g: "#122b56" }[p],
        );
    }),
  );
  for (let i = 0; i < 19; i++)
    rect(X + 3 - i, Y - 14 + Math.sin(i * 0.4) * 1.4, 1, 2, "#ff593c");
  return c.toDataURL();
}
document.documentElement.style.setProperty(
  "--scene",
  "url(" + landscape() + ")",
);
