import assert from 'node:assert/strict';
import test from 'node:test';

import { parseDirectoryListing, safeDecode } from '../../html/projectm-directory-listing.js';
import { parseSongDirectoryListing } from '../../html/projectm-song-loader.js';
import { parseTextureListing } from '../../html/projectm-textures.js';
import { parseMilkDirectoryListing } from '../../html/projectm-weeks-on-fire.js';

const BASE = 'https://host.example/dir/';

/** Apache mod_autoindex with FancyIndexing: a table, sort links, a parent row. */
const APACHE_TABLE = `<!DOCTYPE HTML><html><head><title>Index of /dir</title></head><body>
<h1>Index of /dir</h1>
<table><tr><th><a href="?C=N;O=D">Name</a></th><th><a href="?C=M;O=A">Last modified</a></th></tr>
<tr><th colspan="3"><hr></th></tr>
<tr><td valign="top"><img src="/icons/back.gif"></td><td><a href="/">Parent Directory</a></td></tr>
<tr><td><img src="/icons/image2.gif"></td><td><a href="a%20b.milk">a b.milk</a></td><td>2024-01-01</td></tr>
<tr><td><img src="/icons/image2.gif"></td><td><a href="Second.MILK">Second.MILK</a></td></tr>
<tr><td><img src="/icons/image2.gif"></td><td><a href="tex.jpg">tex.jpg</a></td></tr>
<tr><td><img src="/icons/folder.gif"></td><td><a href="sub/">sub/</a></td></tr>
</table></body></html>`;

/** nginx autoindex: a <pre> with `../` first. */
const NGINX_PRE = `<html><head><title>Index of /dir/</title></head><body>
<h1>Index of /dir/</h1><hr><pre><a href="../">../</a>
<a href="one.milk">one.milk</a>                 01-Jan-2024 00:00     1234
<a href="two.milk">two.milk</a>                 01-Jan-2024 00:00     1234
<a href="pic.png">pic.png</a>                   01-Jan-2024 00:00     99
</pre><hr></body></html>`;

test('parses an Apache table index: skips sort links and the parent row, keeps every entry', () => {
    assert.deepEqual(parseDirectoryListing(APACHE_TABLE, BASE), [
        `${BASE}a%20b.milk`,
        `${BASE}Second.MILK`,
        `${BASE}tex.jpg`,
        `${BASE}sub/`,
    ]);
});

test('parses an nginx <pre> index: skips ../', () => {
    assert.deepEqual(parseDirectoryListing(NGINX_PRE, BASE), [`${BASE}one.milk`, `${BASE}two.milk`, `${BASE}pic.png`]);
});

test('a malformed % escape costs only its own entry, never the listing', () => {
    const html = '<a href="good.milk">g</a><a href="bad%E0%A4%A.milk">b</a><a href="also good.milk">x</a>';
    assert.equal(safeDecode('bad%E0%A4%A.milk'), 'bad%E0%A4%A.milk');
    assert.deepEqual(parseMilkDirectoryListing(html, BASE), [
        `${BASE}good.milk`,
        `${BASE}bad%E0%A4%A.milk`,
        `${BASE}also%20good.milk`,
    ]);
    assert.deepEqual(parseDirectoryListing('<a href="http://[bad">x</a><a href="ok.txt">y</a>', BASE), [
        `${BASE}ok.txt`,
    ]);
});

test('the filter sees the decoded name and the raw href; results are de-duplicated', () => {
    const seen = [];
    const urls = parseDirectoryListing(
        '<a href="a%20b.milk">1</a><A HREF=\'a%20b.milk\'>2</A><a href="c.txt">3</a>',
        BASE,
        {
            filter: (name, href) => {
                seen.push([name, href]);
                return name.endsWith('.milk');
            },
        }
    );
    assert.deepEqual(urls, [`${BASE}a%20b.milk`]);
    assert.deepEqual(seen[0], ['a b.milk', 'a%20b.milk']);
});

test('decodes &amp; in hrefs and ignores fragment-only links', () => {
    assert.deepEqual(parseDirectoryListing('<a href="f.milk?x=1&amp;y=2">f</a><a href="#top">top</a>', BASE), [
        `${BASE}f.milk?x=1&y=2`,
    ]);
});

test('the three call sites share it: song, milk and texture views of the same index', () => {
    assert.equal(parseSongDirectoryListing(APACHE_TABLE, BASE).length, 4);
    assert.deepEqual(parseMilkDirectoryListing(APACHE_TABLE, BASE), [`${BASE}a%20b.milk`, `${BASE}Second.MILK`]);
    assert.deepEqual(parseTextureListing(APACHE_TABLE, BASE), [`${BASE}tex.jpg`]);
    assert.deepEqual(parseMilkDirectoryListing(NGINX_PRE, BASE), [`${BASE}one.milk`, `${BASE}two.milk`]);
});

test('the weeks parser no longer needs a DOMParser: a table index works with one present or not', () => {
    const saved = globalThis.DOMParser;
    globalThis.DOMParser = class {
        parseFromString() {
            throw new Error('parser must not be used');
        }
    };
    try {
        assert.equal(parseMilkDirectoryListing(APACHE_TABLE, BASE).length, 2);
    } finally {
        if (saved === undefined) delete globalThis.DOMParser;
        else globalThis.DOMParser = saved;
    }
});
