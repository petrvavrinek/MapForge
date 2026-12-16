import type {ReactNode} from 'react';
import Link from '@docusaurus/Link';
import useBaseUrl from '@docusaurus/useBaseUrl';
import Layout from '@theme/Layout';
import SeedMap from '../components/SeedMap';
import styles from './index.module.css';

type Example = {image: string; alt: string; title: string; text: string; to: string};

const EXAMPLES: Example[] = [
  {
    image: '/img/home/forest.webp',
    alt: 'A generated forest with roads, clearings and a cliff rim',
    title: 'Forest',
    text: 'Regions, roads, a river, points of interest and scattered trees, closed in by cliffs.',
    to: '/getting-started/examples',
  },
  {
    image: '/img/home/cave.webp',
    alt: 'A generated cave chamber lit along its walls',
    title: 'Cave',
    text: 'Chambers and tunnels in solid rock, with lights along the walls.',
    to: '/realization/caves',
  },
  {
    image: '/img/home/crypt.webp',
    alt: 'A generated crypt made of rooms and corridors',
    title: 'Crypt',
    text: 'A dungeon put together from rooms you build by hand.',
    to: '/realization/room-kits',
  },
];

const TASKS: {title: string; links: [string, string][]}[] = [
  {
    title: 'Make a map',
    links: [
      ['Install the plugin', '/getting-started/installation'],
      ['Make your first map type', '/getting-started/first-map-type'],
      ['Edit a generation graph', '/graph/graph-editor'],
      ['Look up a node', '/graph/nodes/domain-and-sampling'],
      ['Change how a map looks', '/realization/themes'],
    ],
  },
  {
    title: 'Put it in a game',
    links: [
      ['Link maps into a world', '/worlds/world-asset'],
      ['Start and save a session', '/worlds/sessions'],
      ['Travel between maps', '/worlds/travel-and-portals'],
      ['Play in multiplayer', '/worlds/multiplayer'],
      ['Spawn enemies and chests', '/extending/anchor-handlers'],
    ],
  },
  {
    title: 'Go further',
    links: [
      ['Write a node', '/extending/custom-nodes'],
      ['Write a realizer', '/extending/custom-realizers'],
      ['Find out why a map looks wrong', '/tools/debugging'],
      ['Test and profile', '/tools/testing-and-profiling'],
      ['Read how it all works', '/concepts/pipeline'],
    ],
  },
];

function ExampleFigure({image, alt, title, text, to}: Example): ReactNode {
  return (
    <Link to={to} className={styles.example}>
      <img src={useBaseUrl(image)} alt={alt} width={1600} height={900} loading="lazy" />
      <h3>{title}</h3>
      <p>{text}</p>
    </Link>
  );
}

export default function Home(): ReactNode {
  return (
    <Layout title="Maps from a seed, for Unreal Engine 5" description="MapForge is an Unreal Engine 5 plugin that generates maps at runtime from a seed.">
      <SeedMap>
        <h1 className={styles.headline}>Type a seed, get a map</h1>
        <p className={styles.lead}>
          MapForge is a plugin for Unreal Engine 5. You describe a kind of map as a node graph, and it builds a new one from every seed while the game runs.
        </p>
        <p className={styles.start}>
          <Link to="/getting-started/first-map-type">Make your first map type</Link>
          <Link to="/introduction">Read the introduction</Link>
        </p>
      </SeedMap>
      <main className={styles.page}>
        <section>
          <h2>Three maps that ship with the plugin</h2>
          <div className={styles.examples}>
            {EXAMPLES.map((example) => (
              <ExampleFigure key={example.title} {...example} />
            ))}
          </div>
        </section>

        <section className={styles.parts}>
          <h2>You make two things</h2>
          <div className={styles.part}>
            <div>
              <h3>A graph decides the layout</h3>
              <p>
                Nodes place regions, roads, heights and camps. Select a node to see what it made. The result is plain data, so every player's machine gets the same map from the same seed.
              </p>
              <Link to="/graph/graph-editor">Graph editor</Link>
            </div>
            <img src={useBaseUrl('/img/screenshots/graph-basic.png')} alt="A small generation graph: bounds, points, regions, height and layout output" width={1270} height={340} loading="lazy" />
          </div>
          <div className={styles.part}>
            <div>
              <h3>A map type builds it</h3>
              <p>
                It pairs the graph with a theme and a stack of realizers: terrain, water, cliffs, trees, portals, navigation. The editor shows the finished map, updates as you change it, and lists problems.
              </p>
              <Link to="/realization/map-types">Map types</Link>
            </div>
            <img src={useBaseUrl('/img/home/map-type-editor.webp')} alt="The Map Type editor: realizers on the left, the built map in the middle, settings on the right" width={1600} height={900} loading="lazy" />
          </div>
        </section>

        <section>
          <h2>What do you want to do?</h2>
          <div className={styles.tasks}>
            {TASKS.map(({title, links}) => (
              <div key={title}>
                <h3>{title}</h3>
                <ul>
                  {links.map(([label, to]) => (
                    <li key={to}>
                      <Link to={to}>{label}</Link>
                    </li>
                  ))}
                </ul>
              </div>
            ))}
          </div>
        </section>
      </main>
    </Layout>
  );
}
