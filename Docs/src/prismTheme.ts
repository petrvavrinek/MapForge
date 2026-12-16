import type { PrismTheme } from 'prism-react-renderer';

/** Code colours from the map palette: routes for keywords, woodland for strings, water for names, contours for numbers. */
function makeTheme(c: { plain: string; background: string; muted: string; route: string; wood: string; water: string; contour: string }): PrismTheme {
  return {
    plain: { color: c.plain, backgroundColor: c.background },
    styles: [
      { types: ['comment', 'prolog', 'cdata'], style: { color: c.muted } },
      { types: ['punctuation', 'operator'], style: { color: c.muted } },
      { types: ['keyword', 'directive', 'macro', 'important', 'atrule', 'tag'], style: { color: c.route } },
      { types: ['string', 'char', 'attr-value', 'inserted'], style: { color: c.wood } },
      { types: ['function', 'class-name', 'builtin', 'attr-name', 'section', 'selector'], style: { color: c.water } },
      { types: ['number', 'boolean', 'constant', 'symbol'], style: { color: c.contour } },
      { types: ['deleted'], style: { color: c.route } },
    ],
  };
}

export const dayMap = makeTheme({
  plain: '#16302c', background: '#f4f8f0', muted: '#5f746d', route: '#a3174f', wood: '#2f6b3e', water: '#1b669b', contour: '#8f5a1f',
});

export const nightMap = makeTheme({
  plain: '#e3eee6', background: '#0d1c19', muted: '#8ea69b', route: '#ff9dbd', wood: '#93d3a1', water: '#85c8f0', contour: '#e6b87c',
});
