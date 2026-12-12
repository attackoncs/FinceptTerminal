import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { runInNewContext } from 'node:vm';

const html = readFileSync(new URL('../resources/charts/klinechart.html', import.meta.url), 'utf8');
const api = html.slice(html.indexOf('  // --- API exposed to C++'), html.indexOf('  window.updateCandle'));
const bars = (...timestamps) => timestamps.map(timestamp => ({timestamp}));

function setup() {
  const chart = {
    list: [], from: 0, space: 0,
    getDataList() { return this.list; },
    getVisibleRange() { return {from: this.from}; },
    getSize() { return {width: 1200}; },
    applyNewData(data) { this.list = data; this.from = 0; },
    applyMoreData(data) { this.list = data.concat(this.list); this.from += data.length; },
    setBarSpace(space) { this.space = space; },
  };
  const window = {};
  runInNewContext(api, {chart, window, log() {}});
  return {chart, window};
}

test('equity history is only eligible near the oldest visible candle', () => {
  const {chart, window} = setup();
  assert.equal(window.historyBoundary(), 0);
  window.setCandles(bars(3000,4000), true);
  assert.equal(chart.space, 10);
  chart.from = 40;
  assert.equal(window.historyBoundary(), 0);
  chart.from = 2;
  assert.equal(window.historyBoundary(), 3000);
});

test('prepend keeps zoom, old candle anchor and updates made while loading', () => {
  const {chart, window} = setup();
  window.setCandles(bars(3000,4000), true);
  chart.list.push({timestamp:5000});
  chart.space = 23;
  chart.from = 1;
  window.setCandles(bars(1000,2000,3000,4000), true, 3000);
  assert.deepEqual(Array.from(chart.list, bar => bar.timestamp), [1000,2000,3000,4000,5000]);
  assert.equal(chart.space, 23);
  assert.equal(chart.list[chart.from].timestamp, 4000);
});

test('ordinary replacements do not join unrelated history', () => {
  const {chart, window} = setup();
  window.setCandles(bars(3000,4000), true);
  window.setCandles(bars(1000,2000,3000,4000));
  assert.equal(chart.space, 6);
  assert.equal(chart.from, 0);
  window.setCandles(bars(100,200), true, 1000);
  assert.deepEqual(chart.list, bars(100,200));
});
