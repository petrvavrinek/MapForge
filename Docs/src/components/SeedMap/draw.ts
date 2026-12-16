import type { Point, SeedMapData } from './generate';

/** Colours come from custom properties, so the map follows the site's light and dark mode. */
export type MapColours = Record<'paper' | 'ink' | 'wood' | 'woodSymbol' | 'meadow' | 'marsh' | 'water' | 'road' | 'trail' | 'contour' | 'camp', string>;

export type View = { width: number; height: number; centreX: number; centreY: number; scale: number };

const CONTOUR_STEP = 0.16;
/** Every fourth contour is heavier, as on printed maps. */
const INDEX_CONTOUR = 4;

export function readColours(element: Element): MapColours {
  const style = getComputedStyle(element);
  const read = (name: string) => style.getPropertyValue(name).trim();
  return {
    paper: read('--map-paper'),
    ink: read('--map-ink'),
    wood: read('--map-wood'),
    woodSymbol: read('--map-wood-symbol'),
    meadow: read('--map-meadow'),
    marsh: read('--map-marsh'),
    water: read('--map-water'),
    road: read('--map-road'),
    trail: read('--map-trail'),
    contour: read('--map-contour'),
    camp: read('--map-camp'),
  };
}

function tracePolygon(target: CanvasPath, points: Point[]): void {
  points.forEach(([x, y], i) => (i === 0 ? target.moveTo(x, y) : target.lineTo(x, y)));
  target.closePath();
}

/** Contour lines over the visible part of the world: marching squares, one path per weight. */
export function buildContours(map: SeedMapData, view: View): { thin: Path2D; heavy: Path2D } {
  const thin = new Path2D();
  const heavy = new Path2D();
  const cell = 9 / view.scale;
  const left = -view.centreX / view.scale;
  const top = -view.centreY / view.scale;
  const columns = Math.ceil(view.width / view.scale / cell) + 1;
  const rows = Math.ceil(view.height / view.scale / cell) + 1;
  const values = new Float32Array(columns * rows);
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < columns; c++) {
      values[r * columns + c] = map.height(left + c * cell, top + r * cell) / CONTOUR_STEP;
    }
  }
  for (let r = 0; r < rows - 1; r++) {
    for (let c = 0; c < columns - 1; c++) {
      const a = values[r * columns + c];
      const b = values[r * columns + c + 1];
      const d = values[(r + 1) * columns + c];
      const e = values[(r + 1) * columns + c + 1];
      const x = left + c * cell;
      const y = top + r * cell;
      for (let level = Math.ceil(Math.min(a, b, d, e)); level < Math.max(a, b, d, e); level++) {
        const crossings: Point[] = [];
        const cross = (from: number, to: number, x0: number, y0: number, x1: number, y1: number) => {
          if (from < level !== to < level) {
            const t = (level - from) / (to - from);
            crossings.push([x0 + (x1 - x0) * t, y0 + (y1 - y0) * t]);
          }
        };
        cross(a, b, x, y, x + cell, y);
        cross(b, e, x + cell, y, x + cell, y + cell);
        cross(d, e, x, y + cell, x + cell, y + cell);
        cross(a, d, x, y, x, y + cell);
        const path = level % INDEX_CONTOUR === 0 ? heavy : thin;
        for (let i = 0; i + 1 < crossings.length; i += 2) {
          path.moveTo(...crossings[i]);
          path.lineTo(...crossings[i + 1]);
        }
      }
    }
  }
  return { thin, heavy };
}

function strokeReveal(ctx: CanvasRenderingContext2D, points: Point[], progress: number): void {
  const total = points.slice(1).reduce((sum, p, i) => sum + Math.hypot(p[0] - points[i][0], p[1] - points[i][1]), 0);
  let left = total * progress;
  ctx.beginPath();
  ctx.moveTo(...points[0]);
  for (let i = 1; i < points.length && left > 0; i++) {
    const [a, b] = [points[i - 1], points[i]];
    const length = Math.hypot(b[0] - a[0], b[1] - a[1]);
    const t = Math.min(left / Math.max(length, 0.001), 1);
    ctx.lineTo(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t);
    left -= length;
  }
  ctx.stroke();
}

/** @param stage How many steps are drawn. A fraction is a step that is still appearing. */
export function drawMap(ctx: CanvasRenderingContext2D, map: SeedMapData, view: View, colours: MapColours, contours: { thin: Path2D; heavy: Path2D }, stage: number, pixelRatio: number): void {
  const step = (index: number) => Math.min(Math.max(stage - index, 0), 1);
  const [pointsIn, regionsIn, pathsIn, heightsIn, anchorsIn] = [0, 1, 2, 3, 4].map(step);
  const px = 1 / view.scale;

  ctx.setTransform(pixelRatio, 0, 0, pixelRatio, 0, 0);
  ctx.clearRect(0, 0, view.width, view.height);
  ctx.translate(view.centreX, view.centreY);
  ctx.scale(view.scale, view.scale);
  ctx.lineJoin = 'round';
  ctx.lineCap = 'round';

  const boundary = new Path2D();
  tracePolygon(boundary, map.boundary);

  // Regions.
  ctx.save();
  ctx.clip(boundary);
  ctx.globalAlpha = regionsIn;
  for (const region of map.regions) {
    ctx.beginPath();
    tracePolygon(ctx, region.polygon);
    ctx.fillStyle = ctx.strokeStyle = colours[region.kind];
    ctx.lineWidth = px;
    ctx.fill();
    ctx.stroke();
  }
  // Their outlines fade once the paths are in, so the finished map reads as ground.
  ctx.globalAlpha = regionsIn * (0.55 - 0.43 * pathsIn);
  ctx.strokeStyle = colours.ink;
  ctx.lineWidth = px;
  for (const region of map.regions) {
    ctx.beginPath();
    tracePolygon(ctx, region.polygon);
    ctx.stroke();
  }
  ctx.restore();

  // Heights.
  if (heightsIn > 0) {
    ctx.strokeStyle = colours.contour;
    ctx.globalAlpha = heightsIn * 0.5;
    ctx.lineWidth = 0.8 * px;
    ctx.stroke(contours.thin);
    ctx.globalAlpha = heightsIn * 0.85;
    ctx.lineWidth = 1.3 * px;
    ctx.stroke(contours.heavy);
  }

  // Points.
  ctx.globalAlpha = pointsIn * (1 - 0.6 * regionsIn) * (1 - pathsIn);
  ctx.fillStyle = colours.ink;
  for (const [x, y] of map.points) {
    ctx.beginPath();
    ctx.arc(x, y, 3.2, 0, Math.PI * 2);
    ctx.fill();
  }

  // Woodland symbols come with the regions' paths, when the cells stop being cells.
  ctx.globalAlpha = pathsIn;
  ctx.fillStyle = colours.woodSymbol;
  ctx.beginPath();
  for (const [x, y] of map.trees) {
    ctx.moveTo(x, y - 6.5);
    ctx.lineTo(x + 4.2, y + 4.5);
    ctx.lineTo(x - 4.2, y + 4.5);
    ctx.closePath();
  }
  ctx.fill();

  // Paths: a casing in the paper colour under every line keeps crossings readable.
  if (pathsIn > 0) {
    ctx.globalAlpha = 1;
    for (const kind of ['river', 'trail', 'road'] as const) {
      const width = { river: 11, trail: 3.6, road: 7 }[kind];
      for (const path of map.paths.filter((candidate) => candidate.kind === kind)) {
        ctx.setLineDash([]);
        if (kind !== 'river') {
          ctx.strokeStyle = colours.paper;
          ctx.lineWidth = width + 5;
          strokeReveal(ctx, path.points, pathsIn);
        }
        ctx.strokeStyle = { river: colours.water, trail: colours.trail, road: colours.road }[kind];
        ctx.lineWidth = width;
        if (kind === 'trail') {
          ctx.setLineDash([9, 8]);
        }
        strokeReveal(ctx, path.points, pathsIn);
      }
    }
    ctx.setLineDash([]);
  }

  // The edge, with cliff ticks pointing out of the map once there are heights.
  ctx.globalAlpha = Math.max(pointsIn, 0);
  ctx.strokeStyle = colours.ink;
  ctx.lineWidth = 2.4;
  ctx.stroke(boundary);
  if (heightsIn > 0) {
    ctx.globalAlpha = heightsIn;
    ctx.lineWidth = 1.8;
    ctx.beginPath();
    const count = map.boundary.length;
    for (let i = 0; i < count; i++) {
      const [a, b] = [map.boundary[i], map.boundary[(i + 1) % count]];
      const length = Math.hypot(b[0] - a[0], b[1] - a[1]);
      const reach = (i % 2 ? 7 : 12) / length;
      ctx.moveTo(...a);
      ctx.lineTo(a[0] + (b[1] - a[1]) * reach, a[1] - (b[0] - a[0]) * reach);
    }
    ctx.stroke();
  }

  // Places, portals and camps.
  const label = (text: string, [x, y]: Point, offset: number) => {
    const size = Math.max(19, 13 * px);
    ctx.font = `700 ${size}px "Overpass Variable", sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'top';
    ctx.lineWidth = size * 0.3;
    ctx.strokeStyle = colours.paper;
    ctx.strokeText(text, x, y + offset);
    ctx.fillStyle = colours.ink;
    ctx.fillText(text, x, y + offset);
  };
  ctx.globalAlpha = pathsIn;
  for (const { at } of map.places) {
    ctx.beginPath();
    ctx.rect(at[0] - 7, at[1] - 7, 14, 14);
    ctx.fillStyle = colours.ink;
    ctx.strokeStyle = colours.paper;
    ctx.lineWidth = 5;
    ctx.stroke();
    ctx.fill();
  }
  for (const { at } of map.portals) {
    ctx.beginPath();
    ctx.arc(at[0], at[1], 10, 0, Math.PI * 2);
    ctx.fillStyle = colours.paper;
    ctx.fill();
    ctx.strokeStyle = colours.road;
    ctx.lineWidth = 5;
    ctx.stroke();
  }
  ctx.globalAlpha = anchorsIn;
  for (const [x, y] of map.camps) {
    ctx.beginPath();
    ctx.arc(x, y, 21, 0, Math.PI * 2);
    ctx.fillStyle = colours.paper;
    ctx.fill();
    ctx.strokeStyle = colours.camp;
    ctx.lineWidth = 3;
    ctx.stroke();
    // A tent.
    ctx.beginPath();
    ctx.moveTo(x, y - 10);
    ctx.lineTo(x + 12, y + 9);
    ctx.lineTo(x + 4, y + 9);
    ctx.lineTo(x, y + 1);
    ctx.lineTo(x - 4, y + 9);
    ctx.lineTo(x - 12, y + 9);
    ctx.closePath();
    ctx.fillStyle = colours.camp;
    ctx.fill();
  }
  ctx.globalAlpha = pathsIn;
  for (const place of [...map.places, ...map.portals]) {
    label(place.name, place.at, 15);
  }
  ctx.globalAlpha = 1;
}
