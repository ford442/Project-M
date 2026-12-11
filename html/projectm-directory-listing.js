// The one parser for a web server's auto-generated directory index.
//
// Apache's `mod_autoindex` renders a <table> (sort-column links `?C=N;O=D`,
// a "Parent Directory" row); nginx's `autoindex` renders a <pre> with a `../`
// link first. Both are just anchors, so one scan of every `<a href>` covers
// them — no DOMParser (it only exists in a window, and a `pre a` selector
// returns nothing for the table layout) and no layout assumptions.
//
// A single bad entry (a malformed `%` escape, an unparsable href) is skipped on
// its own; it must never cost the rest of the listing.

/**
 * Decode `%XX` escapes, or return the input unchanged when it is malformed.
 *
 * @param {string} text
 */
export function safeDecode(text) {
    try {
        return decodeURIComponent(text);
    } catch {
        return text;
    }
}

/**
 * @param {string} href
 * @returns {boolean} Whether the link is navigation chrome, not a listed entry.
 */
function isChromeLink(href) {
    return (
        href === '' ||
        href === '/' ||
        href === '.' ||
        href === './' ||
        href === '../' ||
        href.startsWith('?') ||
        href.startsWith('#')
    );
}

/**
 * Absolute, de-duplicated URLs of the entries linked from a directory index.
 *
 * @param {string} html
 * @param {string} baseUrl What the index's relative links resolve against.
 * @param {{ filter?: (decodedName: string, href: string) => boolean }} [options]
 *   `filter` gets the entry's decoded link text (`"paper grain.jpg"`) and the raw
 *   href; return false to drop it. Without one every listed entry is kept.
 * @returns {string[]}
 */
export function parseDirectoryListing(html, baseUrl, options = {}) {
    const { filter } = options;
    /** @type {Set<string>} */
    const urls = new Set();
    const anchorRe = /<a\s+[^>]*?href\s*=\s*(?:"([^"]*)"|'([^']*)')[^>]*>/gi;
    let match;
    while ((match = anchorRe.exec(html)) !== null) {
        const href = (match[1] ?? match[2] ?? '').replace(/&amp;/g, '&').trim();
        if (isChromeLink(href)) {
            continue;
        }
        if (filter && !filter(safeDecode(href.split(/[?#]/)[0]), href)) {
            continue;
        }
        try {
            urls.add(new URL(href, baseUrl).href);
        } catch {
            // skip an unparsable href, keep the rest
        }
    }
    return [...urls];
}
