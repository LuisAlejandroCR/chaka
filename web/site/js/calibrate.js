// calibrate.js: moves the four corners of the car screen over the picture by hand, with the mouse, a finger or the arrow
// keys, and gives the numbers for data/scene.json. Only for /?calibrate=1: it changes nothing but the page that is open.

const NAMES = ["Top left", "Top right", "Bottom right", "Bottom left"];
const ARROWS = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] };
const PANEL = { position: "fixed", left: "12px", bottom: "12px", zIndex: 1001, display: "flex", flexWrap: "wrap", gap: "8px", alignItems: "center",
  maxWidth: "calc(100vw - 24px)", boxSizing: "border-box", padding: "10px", borderRadius: "10px", background: "#181614", color: "#f7f5f2" };
const BUTTON = { minHeight: "44px", padding: "0 14px", border: "1px solid #f7f5f2", borderRadius: "8px", background: "#0d0b0a", color: "#f7f5f2", font: "inherit", cursor: "pointer" };
const HANDLE = { position: "absolute", zIndex: 1000, width: "32px", height: "32px", margin: "-16px 0 0 -16px", padding: 0, border: "2px solid #fbbf24",
  borderRadius: "50%", background: "radial-gradient(#fbbf24 0 1.5px, #0006 2.5px)", touchAction: "none", cursor: "move" };

const make = (tag, style, more = {}) => {
  const e = Object.assign(document.createElement(tag), more);
  Object.assign(e.style, style);
  return e;
};

/** frame: the element that shows the whole picture; size: the picture in pixels; corners: top left, top right, bottom right,
 *  bottom left. onChange gets the new corners after every move. */
export function calibrate({ frame, canvas, size: [w, h], corners, onChange }) {
  const at = corners.map(([x, y]) => [Math.round(x), Math.round(y)]);
  if (getComputedStyle(frame).position === "static") frame.style.position = "relative";
  canvas.style.outline = "1px dashed #fbbf24";

  const text = make("code", { fontSize: "14px", userSelect: "all", overflowWrap: "anywhere" });
  const copy = make("button", BUTTON, { type: "button", textContent: "Copy JSON" });
  const through = make("button", BUTTON, { type: "button", textContent: "See through" });
  const panel = make("section", PANEL, { ariaLabel: "Corners of the car screen" });
  panel.append(text, copy, through);

  const handles = NAMES.map((name, i) => {
    const b = make("button", HANDLE, { type: "button" });
    let grab = null;
    const move = (x, y) => {
      at[i] = [Math.min(Math.max(Math.round(x), 0), w), Math.min(Math.max(Math.round(y), 0), h)];
      draw();
      onChange?.(at.map((p) => [...p]));
    };
    const point = (e) => {
      const r = frame.getBoundingClientRect();
      return [(e.clientX - r.left) / r.width * w, (e.clientY - r.top) / r.height * h];
    };
    b.addEventListener("pointerdown", (e) => {
      const [x, y] = point(e);
      grab = [at[i][0] - x, at[i][1] - y];
      b.setPointerCapture(e.pointerId);
    });
    b.addEventListener("pointermove", (e) => {
      if (!grab) return;
      const [x, y] = point(e);
      move(x + grab[0], y + grab[1]);
    });
    for (const end of ["pointerup", "pointercancel"]) b.addEventListener(end, () => { grab = null; });
    b.addEventListener("keydown", (e) => {
      const d = ARROWS[e.key], n = e.shiftKey ? 10 : 1;
      if (!d) return;
      e.preventDefault();
      e.stopPropagation();
      move(at[i][0] + d[0] * n, at[i][1] + d[1] * n);
    });
    return b;
  });

  function draw() {
    handles.forEach((b, i) => {
      const [x, y] = at[i];
      Object.assign(b.style, { left: `${x / w * 100}%`, top: `${y / h * 100}%` });
      b.setAttribute("aria-label", `${NAMES[i]} corner, x ${x}, y ${y}. The arrow keys move it, with Shift by 10.`);
    });
    text.textContent = `"screen": ${JSON.stringify(at)}`;
    copy.textContent = "Copy JSON";
  }

  copy.addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText(text.textContent);
      copy.textContent = "Copied";
    } catch {
      getSelection().selectAllChildren(text);  // no permission: the text is selected, ready to copy by hand
    }
  });
  through.addEventListener("click", () => {
    const on = canvas.style.opacity !== "0.5";
    canvas.style.opacity = on ? "0.5" : "";
    through.setAttribute("aria-pressed", String(on));
  });

  frame.append(...handles);
  document.body.append(panel);
  draw();
}
