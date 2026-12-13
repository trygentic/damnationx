import {existsSync, readFileSync} from 'node:fs';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {test} from 'node:test';
import assert from 'node:assert/strict';

const html = readFileSync(join(dirname(fileURLToPath(import.meta.url)), 'index.html'), 'utf8');

test('the 3D launcher offers 3D Resurrect, Classic and HD 2D, in that order', () => {
  const select = html.match(/<select id="render-mode">([\s\S]*?)<\/select>/);
  assert.ok(select, 'render-mode select exists');
  // Count every <option> start tag, including any the value pattern below cannot read, so an extra option cannot pass.
  assert.equal(select[1].match(/<option\b[^>]*>/g)?.length ?? 0, 3, 'the select has exactly three <option> elements');
  // Text inside the select that is not a well-formed option (the old markup's stray "Classic") is not an option, so nothing else may be there.
  // An end tag may have whitespace before its '>' (valid HTML, as the end-tag test allows), so `</option >` still counts as an option.
  assert.equal(select[1].replace(/<option\b[^>]*>[^<]*<\/option\s*>/g, '').trim(), '', 'the select holds nothing but its options');
  const options = [...select[1].matchAll(/<option\b([^>]*)>([^<]*)<\/option\s*>/g)]
    .map(m => [m[1].match(/\bvalue="([^"]+)"/)?.[1], m[2].trim()]);
  assert.deepEqual(options, [['3d', '3D Resurrect'], ['classic', 'Classic'], ['hd', 'HD 2D']]);
});

test('no closing tag in the launcher page carries attributes', () => {
  // Browsers ignore attributes on end tags, so `</option value="classic">Classic` silently
  // drops the option. Every end tag must be `</name>`, with only whitespace allowed before `>`
  // (valid HTML, not flagged). This reads every end tag, including `</option/value="classic">`,
  // which has no whitespace before its first attribute and which Chrome parses the same way.
  const endTags = [...html.matchAll(/<\/[^>]*(?:>|$)/g)].map(match => match[0]);
  assert.deepEqual(endTags.filter(tag => !/^<\/[a-zA-Z][a-zA-Z0-9-]*\s*>$/.test(tag)), []);
});

const gameRoot = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const hostApp = join(gameRoot, 'host', 'damnationx_host', 'src', 'app');
const gameCore = join(gameRoot, 'Source', 'diablo.cpp');

test('the host and the game core parse every render mode and flag the launcher passes', t => {
  // The launcher hands its choices to the host as command-line arguments. Flags before `--` are the
  // host's; flags after it are handed on to the game core, which parses them in Source/diablo.cpp.
  // A mode or flag that nothing parses stops the game from starting, so the two must stay in step.
  const modes = join(hostApp, 'render_mode.rs');
  const config = join(hostApp, 'config.rs');
  if (![modes, config, gameCore].every(file => existsSync(file))) return t.skip('host sources are not in this checkout');
  const select = html.match(/<select id="render-mode">([\s\S]*?)<\/select>/);
  assert.ok(select, 'render-mode select exists');
  // Read every <option> start tag, and its value from any attribute position as the first test does. A pattern that needs
  // value= first would skip <option selected value="hd">, and that mode's host arm would go unchecked.
  const offered = [...select[1].matchAll(/<option\b([^>]*)>/g)].map(m => m[1].match(/\svalue="([^"]+)"/)?.[1]);
  assert.ok(offered.every(value => value !== undefined), 'every launcher option has a value attribute');
  const modeSource = readFileSync(modes, 'utf8');
  // Each option must parse to the host mode its label names, so a swapped arm (Classic that starts HD 2D) fails here.
  const expected = {'3d': 'World3D', classic: 'Classic', hd: 'Hd2D'};
  for (const value of offered) {
    assert.ok(Object.hasOwn(expected, value), `the launcher offers render mode "${value}", which this test does not know`);
    const arm = modeSource.match(new RegExp(`"${value}"[^=\\n]*=>\\s*Some\\(Self::(\\w+)\\)`));
    assert.ok(arm, `host does not parse render mode "${value}"`);
    assert.equal(arm[1], expected[value], `host parses render mode "${value}" to ${arm[1]}, not ${expected[value]}`);
  }
  // Every flag the launcher passes, read from the launcher itself so that a new flag cannot go unchecked.
  const launcher = readFileSync(join(dirname(fileURLToPath(import.meta.url)), 'bootstrap.mjs'), 'utf8');
  // Accept either quote style: a flag written in double quotes would otherwise be missing from this list and never checked.
  const flags = [...new Set([...launcher.matchAll(/['"](--[a-z][a-z0-9-]*)['"]/g)].map(m => m[1]))].sort();
  assert.deepEqual(flags, ['--config-dir', '--d2r-dir', '--d2r-env', '--d2r-models', '--data-dir', '--hd-dir', '--render-mode', '--rt', '--save-dir']);
  // The host hands every flag after `--` to the game core unchanged. The core parses the three flags below (the host
  // only checks whether --config-dir and --save-dir are present). Every other flag needs a parse arm in the host;
  // a mention in the core cannot stand in for one.
  const coreFlags = ['--config-dir', '--data-dir', '--save-dir'];
  for (const flag of coreFlags) assert.ok(flags.includes(flag), `${flag} is no longer passed by the launcher; update coreFlags`);
  const configSource = readFileSync(config, 'utf8');
  const coreSource = readFileSync(gameCore, 'utf8');
  for (const flag of flags) {
    if (coreFlags.includes(flag)) assert.ok(coreSource.includes(`arg == "${flag}"`), `the game core does not parse ${flag}`);
    else assert.match(configSource, new RegExp(`"${flag}"\\s*=>`), `the host does not parse ${flag}`);
  }
});

test('the launcher passes the chosen render mode to the host, not a fixed one', () => {
  // bootstrap.mjs builds the host arguments. The flag must be followed by the select's value; a fixed mode would start
  // 3D Resurrect for every choice, so Classic and HD 2D would never reach the host even though the select offers them.
  const launcher = readFileSync(join(dirname(fileURLToPath(import.meta.url)), 'bootstrap.mjs'), 'utf8');
  // Accept either quote style, as the flag scan above does.
  assert.match(launcher, /['"]--render-mode['"],\s*\$\(['"]render-mode['"]\)\.value/,
    'bootstrap.mjs must pass the render-mode select value after --render-mode');
});
