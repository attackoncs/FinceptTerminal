import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { runInNewContext, Script } from 'node:vm';

const html = readFileSync(new URL('../resources/charts/klinechart.html', import.meta.url), 'utf8');
for (const [, script] of html.matchAll(/<script(?:\s[^>]*)?>([\s\S]*?)<\/script>/g)) new Script(script);

let draw, volatilityIndicator;
const active = new Set();
const scope = {
  window: {},
  document: { documentElement: { lang: 'zh-CN' } },
  themeFromCss: () => ({ fontFamily: 'sans' }),
  textSizes: () => ({ sm: 14 }),
  klinecharts: { registerIndicator: indicator => {
    if (indicator.name === 'FinceptStrategySignals') draw = indicator.draw;
    else volatilityIndicator = indicator;
  } },
  chart: {
    createIndicator(spec) {
      const name = typeof spec === 'string' ? spec : spec.name;
      active.add(name);
      return name;
    },
    removeIndicator(pane, name) { active.delete(name); },
  },
};
runInNewContext(html.slice(html.indexOf('  var strategyIndicator'), html.indexOf('  // --- API exposed to C++')), scope);

const colors = ['#388BFD', '#F05260'];
const tracks = [{
  name: 'Example',
  bars: [
    [1000, 1, 100, 98, 103],
    [3000, -1, 101, 105, 97],
  ],
}];
const ribbon = [[1000, 0, 102, 98], [2000, 1, 104, 98], [3000, -1, 103, 99], [4000, -1, 102, 96]];
const summary = [['Example', 'Confirmed', 0], ['Trend', 'Down', -1], ['Entry', '101', 0]];
const labels = ['Exit short', 'Short', '', 'Long', 'Exit long', 'Entry %1', 'Target %1', 'Stop %1'];
scope.window.setStrategyTracks(tracks, labels, colors, ribbon, summary);

function render({ strokes = [], zoomX = 1, zoomY = 1, panX = 0, panY = 0, from = 0, to = 4 } = {}) {
  let path;
  const bands = [], markers = [], cards = [], texts = [];
  const ctx = {
    save() {}, restore() {}, setLineDash() {}, rect() {}, clip() {}, closePath() {}, stroke() { strokes.push({color: this.strokeStyle, path}); },
    arc(x, y) { path.push([x, y]); },
    fillText(text, x, y) { texts.push({text, x, y}); },
    beginPath() { path = []; },
    moveTo(x, y) { path.push([x, y]); },
    lineTo(x, y) { path.push([x, y]); },
    fill() {
      if (this.globalAlpha < 1) bands.push({ color: this.fillStyle, path });
      else markers.push(path);
    },
    fillRect() {},
    strokeRect(x, y) { cards.push([x, y]); },
    measureText() { return { width: 67 }; },
  };
  draw({
    ctx,
    kLineDataList: [1000, 2000, 3000, 4000].map(timestamp => ({ timestamp, low: 96, high: 104 })),
    visibleRange: { from, to },
    bounding: { width: 1000, height: 450 },
    xAxis: { convertToPixel: i => 150 + 70 * i * zoomX + panX },
    yAxis: { convertToPixel: price => 250 - (price - 100) * zoomY + panY },
  });
  return { bands, markers, cards, texts };
}

test('trend boundaries follow candle spacing and price scale for both directions', () => {
  const normal = render();
  const zoomed = render({ zoomX: 2, zoomY: 3 });
  assert.deepEqual(normal.bands.map(band => band.color), colors);
  for (const [i, { path: original }] of normal.bands.entries()) {
    const scaled = zoomed.bands[i].path;
    assert.equal(scaled[1][0] - scaled[0][0], 2 * (original[1][0] - original[0][0]));
    assert.equal(scaled.at(-1)[1] - scaled[0][1], 3 * (original.at(-1)[1] - original[0][1]));
  }
});

test('signals and reference cards follow their candles through zoom and pan', () => {
  const normal = render();
  const zoomed = render({ zoomX: 2, zoomY: 3 });
  const moved = render({ zoomX: 2, zoomY: 3, panX: 25, panY: -20 });
  assert.equal(normal.cards.length, 2);
  assert.equal(zoomed.cards.length, 2);
  for (const [i, [x, y]] of normal.cards.entries()) {
    assert.deepEqual(zoomed.cards[i], [x + 140 * i, y + (i === 0 ? 8 : -8)]);
    assert.deepEqual(moved.cards[i], [zoomed.cards[i][0] + 25, zoomed.cards[i][1] - 20]);
    assert.deepEqual(moved.markers[i], zoomed.markers[i].map(([mx, my]) => [mx + 25, my - 20]));
  }
  assert.deepEqual(moved.bands.map(band => band.path),
    zoomed.bands.map(band => band.path.map(([x, y]) => [x + 25, y - 20])));
});

test('trend segments cross the visible edges and offscreen signals do not stick to the price pane', () => {
  assert.deepEqual(render({ from: 1, to: 3 }).bands.map(band => band.color), colors);
  const offscreen = render({ panY: -400 });
  assert.equal(offscreen.markers.length, 0);
  assert.equal(offscreen.cards.length, 0);
});

test('ribbon has a shared boundary at a reversal and survives between sparse signals', () => {
  const [up, down] = render().bands;
  assert.deepEqual(up.path[1], down.path[0]);
  assert.deepEqual(up.path[2], down.path.at(-1));
  assert.equal(down.path.length, 6);
  assert.equal(render().markers.length, 2);
});

test('summary stays in the upper right as the chart moves', () => {
  const header = result => result.texts.find(item => item.text === 'Confirmed');
  const original = header(render());
  assert.ok(original && original.x > 700 && original.y < 60);
  assert.deepEqual(header(render({panX: 23, panY: 19})), original);
});

test('multiple strategies share one ribbon, genuine gaps stay blank, clearing removes the overlay', () => {
  scope.window.setStrategyTracks([...tracks, ...tracks], labels, colors, ribbon, summary);
  assert.equal(render().bands.length, 2);
  scope.window.setStrategyTracks(tracks, labels, colors, ribbon.slice(1, 2).concat(ribbon.slice(3)), summary);
  assert.equal(render().bands.length, 0);
  scope.window.setStrategyTracks([], labels, colors, [], []);
  assert.deepEqual(render(), {bands: [], markers: [], cards: [], texts: []});
});

test('standalone trend and volatility work without a saved strategy and have independent scales', () => {
  scope.window.setStrategyTracks([], labels, colors, ribbon, []);
  assert.ok(active.has('FinceptStrategySignals'));
  const vol = [[1000, -1], [2000, 0.1], [3000, 0.2], [4000, 0.3]];
  scope.window.setStrategyTracks([], labels, colors, [], [], [], vol, 'Volatility');
  assert.ok(active.has(volatilityIndicator.name));
  const values = volatilityIndicator.calc([1000, 2000, 3000, 4000, 5000].map(timestamp => ({timestamp})));
  assert.deepEqual(Array.from(values, point => point.volatility), [undefined, 0.1, 0.2, 0.3, undefined]);
  const tooltip = dataIndex => volatilityIndicator.createTooltipDataSource({
    indicator: { result: values }, crosshair: { dataIndex },
  }).values[0].value;
  assert.equal(tooltip(4), '0.300%');
  assert.equal(tooltip(1), '0.100%');
  assert.equal(tooltip(0), '—');
  assert.equal(render().bands.length, 0);
  scope.window.setStrategyTracks([], labels, colors, [], []);
  assert.equal(active.size, 0);
});

test('breakout warnings have no prices, and zone lines follow candle timestamps', () => {
  const signals = [{name: 'Breakout', bars: [[1000, 3, 0, 0, 0], [3000, -3, 0, 0, 0]]}];
  const guides = [[1000, 4000, 104, 103, 'Resistance', '#f00']];
  scope.window.setStrategyTracks(signals, [...labels, 'Near long', 'Near short'], colors, [], [], guides);
  const strokes = [];
  const result = render({strokes, zoomX: 2, zoomY: 3});
  assert.ok(result.texts.some(item => item.text === 'Near long'));
  assert.ok(result.texts.some(item => item.text === 'Near short'));
  assert.ok(!result.texts.some(item => /Entry|Target|Stop/.test(item.text)));
  assert.ok(result.texts.some(item => item.text === 'Resistance'));
  assert.deepEqual(strokes.find(item => item.color === '#f00').path, [[150, 238], [570, 238]]);
});
