/**
 * Draws the pins of a graph node.
 * The node reference is generated Markdown that lists them as text: "**Inputs:** `Points` (Points), `Mask` (Mask, optional)".
 * This plugin turns that paragraph into a figure with coloured pins, and adds the same colours to the table of pin data types.
 */
type Node = {type: string; tagName?: string; value?: string; properties?: Record<string, unknown>; children?: Node[]};
type Pin = {name: string; type: string; optional: boolean; many: boolean};

/** Types with a colour in custom.css (the colours of the graph editor). */
const PIN_TYPES = new Set([
  'Domain', 'Points', 'Regions', 'Graph', 'Paths', 'HeightField', 'Mask', 'POIs', 'Portals', 'Anchors', 'RoomGraph', 'Layout',
]);

const el = (tagName: string, className: string | null, children: Node[]): Node => ({
  type: 'element',
  tagName,
  properties: className ? {className: className.split(' ')} : {},
  children,
});
const text = (value: string): Node => ({type: 'text', value});

function textOf(node: Node): string {
  return node.value ?? (node.children ?? []).map(textOf).join('');
}

function parsePins(line: string): Pin[] {
  const pins: Pin[] = [];
  for (const match of line.matchAll(/`([^`]+)` \(([^)]*)\)/g)) {
    const [type, ...notes] = match[2].split(',').map((part) => part.trim());
    pins.push({name: match[1], type, optional: notes.includes('optional'), many: notes.includes('multiple links')});
  }
  return pins;
}

function pinItem(pin: Pin): Node {
  const notes = [pin.optional && 'optional', pin.many && 'multiple links'].filter(Boolean).join(', ');
  const children = [
    el('span', `pin-dot pin-${pin.type}${pin.optional ? ' pin-dot--optional' : ''}`, []),
    el('span', 'node-pins__name', [text(pin.name)]),
  ];
  if (pin.type !== pin.name) {
    children.push(text(' '), el('span', 'node-pins__type', [text(pin.type)]));
  }
  if (notes) {
    children.push(text(' '), el('span', 'node-pins__note', [text(notes)]));
  }
  return el('li', null, children);
}

function pinColumn(title: string, pins: Pin[], modifier: string): Node {
  return el('div', `node-pins__side node-pins__side--${modifier}`, [
    el('p', 'node-pins__title', [text(title)]),
    pins.length ? el('ul', null, pins.map(pinItem)) : el('p', 'node-pins__none', [text('None')]),
  ]);
}

/** The paragraph's text with inline code kept in backticks. */
function paragraphSource(node: Node): string {
  return (node.children ?? []).map((child) => (child.tagName === 'code' ? `\`${textOf(child)}\`` : textOf(child))).join('');
}

function isElement(node: Node, tagName: string): boolean {
  return node.type === 'element' && node.tagName === tagName;
}

function colourTypeTable(table: Node): void {
  const cells: Node[] = [];
  const visit = (node: Node) => {
    if (isElement(node, 'tr')) {
      const first = node.children?.find((child) => isElement(child, 'td'));
      if (first) {
        cells.push(first);
      }
      return;
    }
    node.children?.forEach(visit);
  };
  visit(table);
  if (cells.length > 1 && cells.every((cell) => PIN_TYPES.has(textOf(cell).trim()))) {
    for (const cell of cells) {
      cell.properties = {...cell.properties, className: ['pin-type']};
      cell.children = [el('span', `pin-dot pin-${textOf(cell).trim()}`, []), ...(cell.children ?? [])];
    }
  }
}

export default function nodePins() {
  return (tree: Node) => {
    const visit = (parent: Node) => {
      parent.children?.forEach((node, index) => {
        if (isElement(node, 'table')) {
          colourTypeTable(node);
        } else if (isElement(node, 'p')) {
          const source = paragraphSource(node);
          const match = /^Inputs:([\s\S]*)Outputs:([\s\S]*)$/.exec(source);
          if (match) {
            parent.children![index] = el('div', 'node-pins', [
              pinColumn('Inputs', parsePins(match[1]), 'in'),
              pinColumn('Outputs', parsePins(match[2]), 'out'),
            ]);
          }
        } else {
          visit(node);
        }
      });
    };
    visit(tree);
  };
}
