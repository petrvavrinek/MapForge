import { useCallback, useEffect, useMemo, useRef, useState, type ReactNode } from 'react';
import { buildContours, drawMap, readColours, type View } from './draw';
import { generateMap } from './generate';
import styles from './styles.module.css';

const STEPS = ['Points', 'Regions', 'Paths', 'Heights', 'Anchors'];
const FIRST_SEED = 58;
const MAX_SEED = 999999;
const MILLISECONDS_PER_STEP = 420;

function count(amount: number, one: string, many = `${one}s`): string {
  return `${amount} ${amount === 1 ? one : many}`;
}

/** The front page's map: type a seed, and the steps of a graph draw it. `children` is the text beside the map. */
export default function SeedMap({ children }: { children: ReactNode }): ReactNode {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const [seed, setSeed] = useState(FIRST_SEED);
  const [target, setTarget] = useState(STEPS.length);
  const stage = useRef(0);
  const frame = useRef(0);
  const map = useMemo(() => generateMap(seed), [seed]);

  const start = useCallback(() => {
    const canvas = canvasRef.current;
    const ctx = canvas?.getContext('2d');
    if (!canvas || !ctx) {
      return undefined;
    }
    let view: View;
    let contours: ReturnType<typeof buildContours>;
    let colours = readColours(canvas);
    const pixelRatio = Math.min(window.devicePixelRatio || 1, 2);

    const paint = () => drawMap(ctx, map, view, colours, contours, stage.current, pixelRatio);
    const layOut = () => {
      const { width, height } = canvas.getBoundingClientRect();
      const beside = getComputedStyle(canvas).position === 'absolute';
      view = {
        width,
        height,
        centreX: width * (beside ? 0.675 : 0.5),
        centreY: height * 0.5,
        scale: Math.min((height * 0.94) / 960, (width * (beside ? 0.6 : 0.96)) / 1230),
      };
      canvas.width = Math.round(width * pixelRatio);
      canvas.height = Math.round(height * pixelRatio);
      contours = buildContours(map, view);
      paint();
    };

    const still = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    if (still) {
      stage.current = target;
    }
    layOut();

    let last = performance.now();
    const advance = (now: number) => {
      const move = (now - last) / MILLISECONDS_PER_STEP;
      last = now;
      stage.current = stage.current < target ? Math.min(stage.current + move, target) : Math.max(stage.current - move * 3, target);
      paint();
      if (stage.current !== target) {
        frame.current = requestAnimationFrame(advance);
      }
    };
    if (stage.current !== target) {
      frame.current = requestAnimationFrame(advance);
    }

    const sizes = new ResizeObserver(layOut);
    sizes.observe(canvas);
    const theme = new MutationObserver(() => {
      colours = readColours(canvas);
      paint();
    });
    theme.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    document.fonts?.load('700 16px "Overpass Variable"').then(paint, () => undefined);
    return () => {
      cancelAnimationFrame(frame.current);
      sizes.disconnect();
      theme.disconnect();
    };
  }, [map, target]);

  useEffect(start, [start]);

  const changeSeed = (next: number) => {
    stage.current = 0;
    setTarget(STEPS.length);
    setSeed(Math.min(Math.max(Math.trunc(next) || 0, 0), MAX_SEED));
  };

  const rivers = map.paths.filter((path) => path.kind === 'river').length;
  const summary = `${count(map.points.length, 'region')}, ${count(map.places.length, 'point')} of interest, ${count(map.camps.length, 'enemy camp')}, ${rivers ? 'a river' : 'no river'}.`;

  return (
    <header className={styles.hero}>
      <canvas ref={canvasRef} className={styles.canvas} role="img" aria-label={`A map generated from seed ${seed}: ${summary}`} />
      <div className={styles.text}>
        {children}
        <div className={styles.seedRow}>
          <label htmlFor="seed">Seed</label>
          <input id="seed" type="number" min={0} max={MAX_SEED} value={seed} onChange={(event) => changeSeed(event.target.valueAsNumber)} />
          <button type="button" className={styles.newSeed} onClick={() => changeSeed(Math.floor(Math.random() * 10000))}>
            New seed
          </button>
        </div>
        <div className={styles.steps} role="group" aria-label="Draw the map up to this step">
          {STEPS.map((name, i) => (
            <button key={name} type="button" aria-pressed={i + 1 === target} className={i < target ? styles.stepOn : undefined} onClick={() => setTarget(i + 1)}>
              {name}
            </button>
          ))}
        </div>
        <p className={styles.summary} aria-live="polite">
          {summary} This is a sketch drawn in your browser. In Unreal, every step is a node you can change.
        </p>
      </div>
    </header>
  );
}
