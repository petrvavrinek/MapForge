/**
 * A small map generator for the front page: a sketch of what a MapForge outdoor graph does, not the plugin's code.
 * The steps and their order match the Forest example: points, regions, paths, heights, anchors.
 * World units are arbitrary, with the map's middle at the origin. The same seed always gives the same map.
 */
import { Delaunay } from 'd3-delaunay';

export type Point = [number, number];
export type RegionKind = 'wood' | 'meadow' | 'marsh';
export type Region = { polygon: Point[]; kind: RegionKind };
export type Path = { points: Point[]; kind: 'road' | 'trail' | 'river' };
export type Place = { at: Point; name: string };

export type SeedMapData = {
  boundary: Point[];
  points: Point[];
  regions: Region[];
  paths: Path[];
  trees: Point[];
  portals: Place[];
  places: Place[];
  camps: Point[];
  height: (x: number, y: number) => number;
};

/** The map is wider than it is tall. */
const STRETCH = 1.28;
const RADIUS = 400;
const PLACE_NAMES = ['Shrine', 'Ruins', 'Outpost', 'Old camp', 'Well'];

function makeRandom(seed: number): () => number {
  let state = Math.imul(seed ^ 0x9e3779b9, 0x85ebca6b) >>> 0;
  return () => {
    state = (state + 0x6d2b79f5) >>> 0;
    let t = state;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

/** Gradient noise, about -1..1. */
function makeNoise(random: () => number): (x: number, y: number) => number {
  const gradients = Array.from({ length: 256 }, () => {
    const angle = random() * Math.PI * 2;
    return [Math.cos(angle), Math.sin(angle)];
  });
  const order = Array.from({ length: 256 }, (_, i) => i);
  for (let i = 255; i > 0; i--) {
    const j = Math.floor(random() * (i + 1));
    [order[i], order[j]] = [order[j], order[i]];
  }
  const corner = (ix: number, iy: number, dx: number, dy: number) => {
    const g = gradients[order[(order[ix & 255] + iy) & 255]];
    return g[0] * dx + g[1] * dy;
  };
  const fade = (t: number) => t * t * t * (t * (t * 6 - 15) + 10);
  return (x, y) => {
    const ix = Math.floor(x);
    const iy = Math.floor(y);
    const fx = x - ix;
    const fy = y - iy;
    const u = fade(fx);
    const v = fade(fy);
    const top = corner(ix, iy, fx, fy) * (1 - u) + corner(ix + 1, iy, fx - 1, fy) * u;
    const bottom = corner(ix, iy + 1, fx, fy - 1) * (1 - u) + corner(ix + 1, iy + 1, fx - 1, fy - 1) * u;
    return (top * (1 - v) + bottom * v) * 1.5;
  };
}

const distance = (a: Point, b: Point) => Math.hypot(a[0] - b[0], a[1] - b[1]);

/** Chaikin corner cutting; the ends stay. */
function smooth(points: Point[], rounds = 3): Point[] {
  let line = points;
  for (let round = 0; round < rounds && line.length > 2; round++) {
    const next: Point[] = [line[0]];
    for (let i = 0; i < line.length - 1; i++) {
      const [a, b] = [line[i], line[i + 1]];
      next.push([a[0] * 0.75 + b[0] * 0.25, a[1] * 0.75 + b[1] * 0.25], [a[0] * 0.25 + b[0] * 0.75, a[1] * 0.25 + b[1] * 0.75]);
    }
    next.push(line[line.length - 1]);
    line = next;
  }
  return line;
}

export function generateMap(seed: number): SeedMapData {
  const random = makeRandom(seed);
  const shape = makeNoise(random);
  const ground = makeNoise(random);
  const cover = makeNoise(random);

  const boundaryRadius = (angle: number) => RADIUS * (1 + 0.2 * shape(Math.cos(angle) * 1.4 + 7, Math.sin(angle) * 1.4 + 7) + 0.05 * shape(Math.cos(angle) * 5, Math.sin(angle) * 5));
  const onBoundary = (angle: number, inset = 1): Point => [Math.cos(angle) * boundaryRadius(angle) * STRETCH * inset, Math.sin(angle) * boundaryRadius(angle) * inset];
  /** 1 on the boundary, less inside. */
  const edge = (p: Point) => Math.hypot(p[0] / STRETCH, p[1]) / boundaryRadius(Math.atan2(p[1], p[0] / STRETCH));
  const boundary = Array.from({ length: 180 }, (_, i) => onBoundary((i / 180) * Math.PI * 2));

  const height = (x: number, y: number) => {
    const base = ground(x / 330, y / 330) + 0.45 * ground(x / 150 + 40, y / 150) + 0.16 * ground(x / 70, y / 70 + 40);
    const rise = Math.min(Math.max((edge([x, y]) - 0.94) / 0.5, 0), 1);
    return base + rise * 1.1;
  };

  // Points: no two closer than the spacing.
  const points: Point[] = [];
  for (let attempt = 0; attempt < 6000; attempt++) {
    const p: Point = [(random() * 2 - 1) * 660, (random() * 2 - 1) * 520];
    if (edge(p) < 1.12 && points.every((other) => distance(p, other) > 52)) {
      points.push(p);
    }
  }

  // Regions: one cell per point, its kind from noise.
  const delaunay = Delaunay.from(points);
  const voronoi = delaunay.voronoi([-700, -560, 700, 560]);
  const inside = points.map((p) => edge(p) < 0.93);
  const kinds: RegionKind[] = points.map(([x, y]) => {
    const value = cover(x / 260, y / 260);
    return value > 0.04 ? 'wood' : value < -0.34 ? 'marsh' : 'meadow';
  });
  const regions = points.map((_, i) => ({ polygon: voronoi.cellPolygon(i) as Point[], kind: kinds[i] }));

  // Paths: cheapest way over the cells, avoiding slopes and cells the river uses.
  const playable = points.map((_, i) => i).filter((i) => inside[i]);
  const nearestCell = (p: Point) => playable.reduce((best, i) => (distance(points[i], p) < distance(points[best], p) ? i : best), playable[0]);
  const wet = new Set<number>();
  const route = (from: number, isGoal: (cell: number) => boolean, stepCost: (a: number, b: number) => number): number[] => {
    const cost = new Map<number, number>([[from, 0]]);
    const previous = new Map<number, number>();
    const open = new Set([from]);
    while (open.size > 0) {
      let current = -1;
      for (const cell of open) {
        if (current < 0 || cost.get(cell)! < cost.get(current)!) {
          current = cell;
        }
      }
      open.delete(current);
      if (isGoal(current)) {
        const cells = [current];
        while (previous.has(cells[0])) {
          cells.unshift(previous.get(cells[0])!);
        }
        return cells;
      }
      for (const next of delaunay.neighbors(current)) {
        if (!inside[next]) {
          continue;
        }
        const total = cost.get(current)! + stepCost(current, next);
        if (total < (cost.get(next) ?? Infinity)) {
          cost.set(next, total);
          previous.set(next, current);
          open.add(next);
        }
      }
    }
    return [];
  };
  const groundAt = (cell: number) => height(points[cell][0], points[cell][1]);
  const walkCost = (a: number, b: number) => distance(points[a], points[b]) * (1 + 7 * Math.abs(groundAt(a) - groundAt(b)) + (wet.has(b) ? 2.5 : 0));
  const flowCost = (a: number, b: number) => distance(points[a], points[b]) * (1.6 + 1.5 * groundAt(b));

  const paths: Path[] = [];
  const entryAngle = random() * Math.PI * 2;
  const exitAngle = entryAngle + Math.PI + (random() - 0.5) * 0.9;
  const sideAngle = entryAngle + Math.PI * 0.5 + (random() - 0.5) * 0.6;

  if (random() < 0.75) {
    const source = entryAngle + Math.PI * 0.5 + (random() - 0.5) * 0.5 + Math.PI * 0.22;
    const mouth = source + Math.PI + (random() - 0.5) * 0.7;
    const end = nearestCell(onBoundary(mouth, 0.94));
    const cells = route(nearestCell(onBoundary(source, 0.94)), (cell) => cell === end, (a, b) => Math.max(flowCost(a, b), 1));
    cells.forEach((cell) => wet.add(cell));
    paths.push({ kind: 'river', points: smooth([onBoundary(source), ...cells.map((cell) => points[cell]), onBoundary(mouth)]) });
  }

  const portals: Place[] = [
    { name: 'Entry', at: onBoundary(entryAngle, 0.95) },
    { name: 'Exit', at: onBoundary(exitAngle, 0.95) },
    { name: 'Side cave', at: onBoundary(sideAngle, 0.95) },
  ];
  const exitCell = nearestCell(portals[1].at);
  const road = route(nearestCell(portals[0].at), (cell) => cell === exitCell, walkCost);
  const network = new Set(road);
  paths.push({ kind: 'road', points: smooth([portals[0].at, ...road.map((cell) => points[cell]), portals[1].at]) });

  const places: Place[] = [];
  const names = [...PLACE_NAMES];
  const wanted = 3 + Math.floor(random() * 2);
  for (let attempt = 0; attempt < 400 && places.length < wanted; attempt++) {
    const cell = playable[Math.floor(random() * playable.length)];
    const at = points[cell];
    const clear = [...portals, ...places].every((other) => distance(other.at, at) > 170);
    if (clear && edge(at) < 0.8 && !network.has(cell) && !wet.has(cell)) {
      places.push({ at, name: names.splice(Math.floor(random() * names.length), 1)[0] });
    }
  }
  for (const place of [portals[2], ...places]) {
    const cells = route(nearestCell(place.at), (cell) => network.has(cell), walkCost);
    cells.forEach((cell) => network.add(cell));
    paths.push({ kind: 'trail', points: smooth([place.at, ...cells.map((cell) => points[cell])]) });
  }

  const pathPoints = paths.flatMap((path) => path.points);
  const nearestPath = (p: Point) => pathPoints.reduce((best, other) => Math.min(best, distance(p, other)), Infinity);

  // Anchors: camps keep away from paths, places and each other.
  const camps: Point[] = [];
  const campCount = 3 + Math.floor(random() * 3);
  for (let attempt = 0; attempt < 600 && camps.length < campCount; attempt++) {
    const at = points[playable[Math.floor(random() * playable.length)]];
    const gap = attempt < 300 ? 62 : 40;
    if (edge(at) < 0.84 && nearestPath(at) > gap && places.every((place) => distance(place.at, at) > 90) && camps.every((camp) => distance(camp, at) > 130)) {
      camps.push(at);
    }
  }

  const trees: Point[] = [];
  for (let y = -500; y < 500; y += 19) {
    for (let x = -640; x < 640; x += 19) {
      const p: Point = [x + (random() - 0.5) * 13, y + (random() - 0.5) * 13];
      if (edge(p) < 0.95 && kinds[delaunay.find(p[0], p[1])] === 'wood' && nearestPath(p) > 13 && camps.every((camp) => distance(camp, p) > 24) && places.every((place) => distance(place.at, p) > 24)) {
        trees.push(p);
      }
    }
  }

  return { boundary, points: points.filter((p) => edge(p) < 1), regions, paths, trees, portals, places, camps, height };
}
