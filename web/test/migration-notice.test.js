'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const source = fs.readFileSync(path.join(__dirname, '../public/site.js'), 'utf8');
const start = source.indexOf('// The notice is restricted to Vercel;');
const end = source.indexOf('\nbuildLayout();', start);
assert.ok(start >= 0 && end > start, 'migration notice block is present');
const noticeCode = source.slice(start, end);

function renderNotice(hostname, lang) {
  const head = [];
  const body = [];
  function createElement(tag) {
    return {
      tag,
      children: [],
      attributes: {},
      setAttribute(name, value) { this.attributes[name] = value; },
      append(...nodes) { this.children.push(...nodes); },
    };
  }
  const document = {
    documentElement: { lang },
    createElement,
    head: { append(node) { head.push(node); } },
    body: { prepend(node) { body.unshift(node); } },
  };
  vm.runInNewContext(noticeCode, { document, location: { hostname } });
  return { head, body };
}

test('Russian Vercel pages show the shutdown notice and destination', () => {
  const { head, body } = renderNotice('deix-sepia.vercel.app', 'ru');
  assert.equal(head[0].href, '/migration-notice.css?v=2');
  assert.equal(body.length, 1);
  assert.match(body[0].children[0].textContent, /устарел/);
  assert.match(body[0].children[1].textContent, /скоро.*отключён/i);
  assert.equal(body[0].children[2].href, 'https://www.deix.work.gd/');
  assert.equal(body[0].children[2].textContent, 'www.deix.work.gd');
});

test('English Vercel pages show the translated notice', () => {
  const { body } = renderNotice('DEIX-SEPIA.VERCEL.APP', 'en');
  assert.match(body[0].children[0].textContent, /outdated/);
  assert.match(body[0].children[1].textContent, /shut down soon/);
});

test('the new site does not display the Vercel notice', () => {
  const { head, body } = renderNotice('www.deix.work.gd', 'ru');
  assert.equal(head.length, 0);
  assert.equal(body.length, 0);
});
