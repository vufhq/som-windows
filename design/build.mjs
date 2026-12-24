#!/usr/bin/env node
// Generates every platform's tokens from design/tokens.json, the one source:
//   src/som_tokens.h            Windows (Dear ImGui, C++)
//   design/dist/SomTokens.swift Mac and iPhone (SwiftUI)
//   design/dist/som-tokens.css  the website and any web view
// Run from anywhere: `node design/build.mjs`. `--check` exits 1 when an output is stale.
import { readFileSync, writeFileSync, mkdirSync, existsSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..');
const tokens = JSON.parse(readFileSync(join(here, 'tokens.json'), 'utf8'));
const check = process.argv.includes('--check');

// --- Reading the tokens ---------------------------------------------------------------------------

const theme = tokens.color.themes[0].id;
const colorValue = (t) => (typeof t.value === 'string' ? t.value : t.value[theme]);

function rgba(hex) {
  const h = hex.replace('#', '');
  const full = h.length <= 4 ? [...h].map((c) => c + c).join('') : h;
  const n = (i) => parseInt(full.slice(i, i + 2), 16);
  return { r: n(0), g: n(2), b: n(4), a: full.length === 8 ? n(6) : 255 };
}

const px = (v) => {
  const m = /^(-?[\d.]+)px$/.exec(String(v));
  if (!m) throw new Error(`Expected a px length, got ${v}`);
  return Number(m[1]);
};
const em = (v) => (v === undefined ? 0 : Number(String(v).replace('em', '')));
const seconds = (v) => {
  const m = /^([\d.]+)(ms|s)$/.exec(v);
  if (!m) throw new Error(`Expected a duration, got ${v}`);
  return m[2] === 'ms' ? Number(m[1]) / 1000 : Number(m[1]);
};
const bezier = (v) => {
  const m = /^cubic-bezier\(([^)]+)\)$/.exec(v);
  if (!m) throw new Error(`Expected cubic-bezier(), got ${v}`);
  return m[1].split(',').map(Number);
};
function shadow(v) {
  const m = /^(-?[\d.]+)(?:px)? (-?[\d.]+)(?:px)? ([\d.]+)(?:px)? (#[0-9a-f]+)$/i.exec(v);
  if (!m) throw new Error(`Expected "x y blur #color", got ${v}`);
  return { x: Number(m[1]), y: Number(m[2]), blur: Number(m[3]), color: rgba(m[4]) };
}

// Families whose names carry their family as a prefix ("space-4" in spacing).
const prefixes = { spacing: 'space-', radius: 'radius-', size: 'size-', layout: 'layout-', duration: 'duration-', easing: 'ease-', shadow: 'shadow-' };
const strip = (family, name) => (prefixes[family] && name.startsWith(prefixes[family]) ? name.slice(prefixes[family].length) : name);
const words = (s) => s.split(/[-_.]/).filter(Boolean);
const pascal = (s) => words(s).map((w) => w[0].toUpperCase() + w.slice(1)).join('');
const camel = (s) => { const p = pascal(s); return p[0].toLowerCase() + p.slice(1); };
const cppName = (family, name) => 'k' + pascal(strip(family, name));
const swiftName = (family, name, lead) => { const c = camel(strip(family, name)); return /^\d/.test(c) ? lead + c : c; };
const num = (n) => (Number.isInteger(n) ? n.toFixed(1) : String(n));
const list = (family) => tokens[family]?.tokens ?? [];
const styles = tokens.type.groups.flatMap((g) => g.styles);
const fontFile = (weight) => tokens.type.fonts.find((f) => Number(f.weight) === weight)?.file;
const postScript = { 400: 'Inter-Regular', 500: 'Inter-Medium', 600: 'Inter-SemiBold' };
const banner = 'Generated from design/tokens.json by design/build.mjs. Do not edit: change the tokens and rerun.';

// --- C++ (Dear ImGui) -----------------------------------------------------------------------------

function cpp() {
  const out = [`// ${banner}`, '#pragma once', '#include "imgui.h"', '', 'namespace som::tokens {', ''];
  const comment = (t) => `// ${t.usage}`;

  out.push('// Colors as ImU32 (IM_COL32: red, green, blue, alpha).', 'namespace color {');
  for (const t of tokens.color.tokens) {
    const c = rgba(colorValue(t));
    out.push(comment(t), `inline constexpr ImU32 ${cppName('color', t.name)} = IM_COL32(${c.r}, ${c.g}, ${c.b}, ${c.a});`);
  }
  out.push('} // namespace color', '');

  out.push('// Lengths in logical pixels at 100% scaling: multiply by the DPI scale before drawing.');
  for (const [family, ns] of [['spacing', 'space'], ['radius', 'radius'], ['size', 'size'], ['layout', 'layout']]) {
    out.push(`namespace ${ns} {`);
    for (const t of list(family)) out.push(comment(t), `inline constexpr float ${cppName(family, t.name)} = ${num(px(t.value))}f;`);
    out.push(`} // namespace ${ns}`, '');
  }

  out.push('namespace shadow {', 'struct Shadow { float x, y, blur; ImU32 color; };');
  for (const t of list('shadow')) {
    const s = shadow(t.value);
    out.push(comment(t), `inline constexpr Shadow ${cppName('shadow', t.name)}{${num(s.x)}f, ${num(s.y)}f, ${num(s.blur)}f, IM_COL32(${s.color.r}, ${s.color.g}, ${s.color.b}, ${s.color.a})};`);
  }
  out.push('} // namespace shadow', '');

  out.push('// Durations in seconds.', 'namespace duration {');
  for (const t of list('duration')) out.push(comment(t), `inline constexpr float ${cppName('duration', t.name)} = ${num(seconds(t.value))}f;`);
  out.push('} // namespace duration', '');

  out.push('// Cubic-bezier control points.', 'namespace easing {', 'struct Bezier { float x1, y1, x2, y2; };');
  for (const t of list('easing')) out.push(comment(t), `inline constexpr Bezier ${cppName('easing', t.name)}{${bezier(t.value).map((n) => num(n) + 'f').join(', ')}};`);
  out.push('} // namespace easing', '');

  out.push('// Text styles: size and line height in logical pixels, tracking in em (multiply by size).', 'namespace type {',
    'struct Style { float size, lineHeight; int weight; float tracking; const char* file; };');
  for (const s of styles) {
    const file = fontFile(s.fontWeight).split('/').pop();
    out.push(`// ${s.usage}`, `inline constexpr Style ${cppName('type', s.name)}{${num(px(s.fontSize))}f, ${num(px(s.lineHeight))}f, ${s.fontWeight}, ${num(em(s.letterSpacing))}f, "${file}"};`);
  }
  out.push('} // namespace type', '', '} // namespace som::tokens', '');
  return out.join('\n');
}

// --- Swift (SwiftUI, macOS 13 and iOS 16) ---------------------------------------------------------

function swift() {
  const out = [`// ${banner}`, '// Add Inter-Regular.ttf, Inter-Medium.ttf and Inter-SemiBold.ttf to the target and list them under',
    '// UIAppFonts (iOS) or ATSApplicationFontsPath (macOS).', 'import SwiftUI', '', 'public enum SomTokens {'];
  const doc = (t, indent) => `${indent}/// ${t.usage}`;
  const f = (n) => (Math.round(n * 10000) / 10000).toString();

  out.push('  public enum Colors {');
  for (const t of tokens.color.tokens) {
    const c = rgba(colorValue(t));
    out.push(doc(t, '    '), `    public static let ${swiftName('color', t.name, 'c')} = Color(.sRGB, red: ${f(c.r / 255)}, green: ${f(c.g / 255)}, blue: ${f(c.b / 255)}, opacity: ${f(c.a / 255)})`);
  }
  out.push('  }', '');

  for (const [family, type, lead] of [['spacing', 'Space', 's'], ['radius', 'Radius', 'r'], ['size', 'Size', 'z'], ['layout', 'Layout', 'l']]) {
    out.push(`  public enum ${type} {`);
    for (const t of list(family)) out.push(doc(t, '    '), `    public static let ${swiftName(family, t.name, lead)}: CGFloat = ${px(t.value)}`);
    out.push('  }', '');
  }

  out.push('  public struct Shadow { public let color: Color; public let radius, x, y: CGFloat }', '  public enum Shadows {');
  for (const t of list('shadow')) {
    const s = shadow(t.value);
    out.push(doc(t, '    '), `    public static let ${swiftName('shadow', t.name, 'h')} = Shadow(color: Color(.sRGB, red: ${f(s.color.r / 255)}, green: ${f(s.color.g / 255)}, blue: ${f(s.color.b / 255)}, opacity: ${f(s.color.a / 255)}), radius: ${s.blur / 2}, x: ${s.x}, y: ${s.y})`);
  }
  out.push('  }', '');

  out.push('  public enum Duration {');
  for (const t of list('duration')) out.push(doc(t, '    '), `    public static let ${swiftName('duration', t.name, 'd')}: TimeInterval = ${seconds(t.value)}`);
  out.push('  }', '');

  out.push('  public enum Easing {');
  for (const t of list('easing')) {
    const [a, b, c, d] = bezier(t.value);
    out.push(doc(t, '    '), `    public static func ${swiftName('easing', t.name, 'e')}(_ duration: TimeInterval = Duration.base) -> Animation { .timingCurve(${a}, ${b}, ${c}, ${d}, duration: duration) }`);
  }
  out.push('  }', '');

  out.push('  public struct TextStyle {',
    '    public let fontName: String',
    '    public let size, lineHeight: CGFloat',
    '    public let weight: Font.Weight',
    '    public let tracking: CGFloat // em',
    '    public var font: Font { .custom(fontName, size: size) }',
    '    public var kerning: CGFloat { tracking * size }',
    '    public var lineSpacing: CGFloat { lineHeight - size }',
    '  }', '', '  public enum Typography {');
  const weights = { 400: '.regular', 500: '.medium', 600: '.semibold' };
  for (const s of styles) {
    out.push(`    /// ${s.usage}`, `    public static let ${swiftName('type', s.name, 't')} = TextStyle(fontName: "${postScript[s.fontWeight]}", size: ${px(s.fontSize)}, lineHeight: ${px(s.lineHeight)}, weight: ${weights[s.fontWeight]}, tracking: ${em(s.letterSpacing)})`);
  }
  out.push('  }', '}', '', 'public extension View {', '  /// Sets a som text style: face, size, tracking and line height.',
    '  func somText(_ style: SomTokens.TextStyle) -> some View {',
    '    font(style.font).tracking(style.kerning).lineSpacing(style.lineSpacing)', '  }', '}', '');
  return out.join('\n');
}

// --- CSS ------------------------------------------------------------------------------------------

function css() {
  const out = [`/* som — generated from tokens.json */`, `/* ${banner} Font URLs are relative to this file. */`];
  for (const font of tokens.type.fonts) {
    out.push(`@font-face { font-family: "${font.family}"; src: url("${font.file.replace('fonts/', './fonts/')}") format("truetype"); font-weight: ${font.weight}; font-style: normal; font-display: swap; }`);
  }
  out.push(`:root, [data-theme="${theme}"] {`);
  for (const t of tokens.color.tokens) out.push(`  --${t.name}: ${colorValue(t)};`);
  for (const t of list('shadow')) out.push(`  --${t.name}: ${t.value};`);
  out.push('}', ':root {');
  for (const family of ['spacing', 'radius', 'size', 'layout', 'duration', 'easing']) for (const t of list(family)) out.push(`  --${t.name}: ${t.value};`);
  for (const [key, stack] of Object.entries(tokens.type.families)) out.push(`  --font-${key}: ${stack};`);
  out.push('}');
  for (const g of tokens.type.groups) {
    for (const s of g.styles) {
      out.push(`.${s.name} { font-family: var(--font-${g.family}); font-size: ${s.fontSize}; line-height: ${s.lineHeight}; font-weight: ${s.fontWeight};${s.letterSpacing ? ` letter-spacing: ${s.letterSpacing};` : ''} }`);
    }
  }
  return out.join('\n') + '\n';
}

// --- Write ----------------------------------------------------------------------------------------

const outputs = [
  [join(root, 'src', 'som_tokens.h'), cpp()],
  [join(here, 'dist', 'SomTokens.swift'), swift()],
  [join(here, 'dist', 'som-tokens.css'), css()],
];
let stale = false;
for (const [path, text] of outputs) {
  const current = existsSync(path) ? readFileSync(path, 'utf8') : '';
  if (current === text) continue;
  stale = true;
  if (check) { console.error(`stale: ${path}`); continue; }
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(path, text);
  console.log(`wrote ${path}`);
}
if (check && stale) process.exit(1);
if (!stale) console.log('tokens are up to date');
