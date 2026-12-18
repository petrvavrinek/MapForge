import type {SidebarsConfig} from '@docusaurus/plugin-content-docs';

const sidebars: SidebarsConfig = {
  docs: [
    'intro',
    {
      type: 'category',
      label: 'Getting started',
      collapsed: false,
      items: ['getting-started/installation', 'getting-started/examples', 'getting-started/first-map-type'],
    },
    {
      type: 'category',
      label: 'Concepts',
      items: ['concepts/pipeline', 'concepts/layout', 'concepts/determinism', 'concepts/gameplay-tags'],
    },
    {
      type: 'category',
      label: 'Generation graph',
      items: [
        'graph/graph-editor',
        'graph/variables-and-subgraphs',
        {
          type: 'category',
          label: 'Node reference',
          items: [
            'graph/nodes/domain-and-sampling',
            'graph/nodes/regions',
            'graph/nodes/topology-and-pois',
            'graph/nodes/paths',
            'graph/nodes/height',
            'graph/nodes/masks',
            'graph/nodes/anchors',
            'graph/nodes/dungeon',
            'graph/nodes/validation',
            'graph/nodes/utility',
          ],
        },
      ],
    },
    {
      type: 'category',
      label: 'Realization',
      items: [
        'realization/map-types',
        'realization/themes',
        'realization/realizers',
        'realization/pcg-scatter',
        'realization/prefabs-and-anchors',
        'realization/caves',
        'realization/room-kits',
      ],
    },
    {
      type: 'category',
      label: 'Worlds and multiplayer',
      items: ['worlds/world-asset', 'worlds/sessions', 'worlds/travel-and-portals', 'worlds/multiplayer', 'worlds/minimap'],
    },
    {
      type: 'category',
      label: 'Tools',
      items: ['tools/preview-actor', 'tools/debugging', 'tools/testing-and-profiling', 'tools/settings'],
    },
    {
      type: 'category',
      label: 'Extending MapForge',
      items: ['extending/custom-nodes', 'extending/custom-realizers', 'extending/anchor-handlers', 'extending/link-conditions'],
    },
  ],
};

export default sidebars;
