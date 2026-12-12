import {themes as prismThemes} from 'prism-react-renderer';
import type {Config} from '@docusaurus/types';
import type * as Preset from '@docusaurus/preset-classic';

const url = process.env.DOCS_URL ?? 'https://petrvavrinek.github.io';
const baseUrl = process.env.DOCS_BASE_URL ?? '/MapForge/';

const config: Config = {
  title: 'MapForge',
  tagline: 'Seed-driven procedural maps for Unreal Engine 5',
  favicon: 'img/logo.svg',
  url,
  baseUrl,
  onBrokenLinks: 'throw',
  organizationName: 'petrvavrinek',
  projectName: 'MapForge',
  trailingSlash: false,
  onBrokenAnchors: 'warn',

  markdown: {
    // .md files are plain CommonMark (no JSX), .mdx files are MDX.
    format: 'detect',
    mermaid: true,
    hooks: {
      onBrokenMarkdownLinks: 'throw',
    },
  },
  themes: ['@docusaurus/theme-mermaid'],
  clientModules: ['./src/clientModules/d3Transition.ts'],

  i18n: {
    defaultLocale: 'en',
    locales: ['en'],
  },

  presets: [
    [
      'classic',
      {
        docs: {
          routeBasePath: '/',
          sidebarPath: './sidebars.ts',
        },
        blog: false,
        theme: {
          customCss: './src/css/custom.css',
        },
      } satisfies Preset.Options,
    ],
  ],

  themeConfig: {
    colorMode: {
      defaultMode: 'dark',
      respectPrefersColorScheme: true,
    },
    navbar: {
      title: 'MapForge',
      logo: {
        alt: 'MapForge',
        src: 'img/logo.svg',
      },
      items: [
        {type: 'docSidebar', sidebarId: 'docs', position: 'left', label: 'Docs'},
        {to: '/graph/nodes/domain-and-sampling', label: 'Node reference', position: 'left'},
        {to: '/realization/realizers', label: 'Realizer reference', position: 'left'},
        {href: 'https://github.com/petrvavrinek/MapForge', label: 'GitHub', position: 'right'},
      ],
    },
    footer: {
      style: 'dark',
      copyright: `MapForge, a procedural map plugin for Unreal Engine 5.`,
    },
    prism: {
      theme: prismThemes.github,
      darkTheme: prismThemes.dracula,
      additionalLanguages: ['cpp', 'ini', 'python', 'bash'],
    },
    mermaid: {
      theme: {light: 'neutral', dark: 'dark'},
      options: {
        fontFamily: 'system-ui, -apple-system, "Segoe UI", Roboto, Ubuntu, sans-serif',
        flowchart: {curve: 'basis', padding: 14, nodeSpacing: 36, rankSpacing: 48},
        sequence: {actorMargin: 60, boxMargin: 8, noteMargin: 12, mirrorActors: false},
      },
    },
  } satisfies Preset.ThemeConfig,
};

export default config;
