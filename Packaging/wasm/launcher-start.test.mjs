import {readFileSync} from 'node:fs';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {test} from 'node:test';
import assert from 'node:assert/strict';

const html = readFileSync(join(dirname(fileURLToPath(import.meta.url)), 'index.html'), 'utf8');

test('a launcher script that does not load is reported on the page, not left at "Restoring"', () => {
  // When the module script cannot run, bootstrap.mjs never sets #status, so the static "Restoring your local files…"
  // text would stay on screen with nothing to say why. The module tag must name an onerror handler, and that handler
  // must sit in a classic script (no type attribute), because only a classic script still runs when modules are refused.
  const tag = html.match(/<script type="module" src="bootstrap\.mjs"([^>]*)><\/script>/);
  assert.ok(tag, 'the launcher module tag exists');
  const handler = tag[1].match(/\sonerror="(\w+)\(\)"/)?.[1];
  assert.ok(handler, 'the launcher module tag names an onerror handler');
  const classic = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)]
    .map(match => match[1])
    .find(code => code.includes(`function ${handler}() {`));
  assert.ok(classic, `${handler} is defined in a classic script`);
  // Run the handler against a stub page, so the check covers what the player sees rather than the wording of the code.
  const elements = {status: {textContent: 'Restoring your local files…'}, error: {textContent: ''}};
  const stubDocument = {getElementById: id => elements[id]};
  new Function('document', `${classic}\nreturn ${handler};`)(stubDocument)();
  assert.equal(elements.status.textContent, 'The game could not start.');
  assert.notEqual(elements.error.textContent.trim(), '', 'the page names the likely cause');
});
