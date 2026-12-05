// CrossRhythm Website Sync receiver as a Cloudflare Worker, storing in KV.
//
// Setup:
//   1. Create a KV namespace and bind it to the Worker as BOOKS.
//   2. Add a secret SYNC_TOKEN (wrangler secret put SYNC_TOKEN) and use the
//      same value as the site's Token on the reader.
//   3. Use the Worker's https:// URL as the Site URL.
//
// Stored keys:
//   books.json        { books: [...], reading: {...} | null, updatedAt }
//   cover:<key>       the cover image (type in the KV metadata)
//
// GET <worker url>/books.json returns the stored list for your site to read.

const SCHEMA = "crossrhythm.books/1";

function json(status, body) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "Content-Type": "application/json" },
  });
}

// Books match by key first, then by title + author (keys change when a book
// is downloaded again or read on another device).
function sameBook(a, b) {
  return a.key === b.key || (a.title === b.title && (a.author || "") === (b.author || ""));
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);

    if (request.method === "GET" && url.pathname.endsWith("/books.json")) {
      const stored = await env.BOOKS.get("books.json");
      return new Response(stored || '{"books":[],"reading":null}', {
        headers: { "Content-Type": "application/json", "Access-Control-Allow-Origin": "*" },
      });
    }
    if (request.method !== "POST") return json(405, { error: "POST only" });
    if (request.headers.get("Authorization") !== `Bearer ${env.SYNC_TOKEN}`) {
      return json(401, { error: "bad token" });
    }

    const type = request.headers.get("Content-Type") || "";

    // Cover upload.
    if (type.startsWith("image/")) {
      const key = request.headers.get("X-Book-Key");
      if (!/^[0-9a-f]{16}$/.test(key || "")) return json(400, { error: "bad key" });
      await env.BOOKS.put(`cover:${key}`, await request.arrayBuffer(), { metadata: { type } });
      return json(200, { ok: true });
    }

    // Books message.
    let message;
    try {
      message = await request.json();
    } catch {
      return json(400, { error: "not JSON" });
    }
    if (message.schema !== SCHEMA) return json(400, { error: "unknown schema" });

    const stored = JSON.parse((await env.BOOKS.get("books.json")) || '{"books":[]}');
    const books = stored.books || [];
    for (const incoming of message.books || []) {
      const i = books.findIndex((b) => sameBook(b, incoming));
      if (i >= 0) books[i] = { ...books[i], ...incoming };
      else books.push(incoming);
    }
    books.sort((a, b) => (b.finished || "").localeCompare(a.finished || ""));
    await env.BOOKS.put(
      "books.json",
      JSON.stringify({ books, reading: message.reading || null, updatedAt: message.sentAt || null }),
    );

    // Ask only for covers this Worker does not have yet.
    const have = new Set();
    let cursor;
    do {
      const page = await env.BOOKS.list({ prefix: "cover:", cursor });
      for (const k of page.keys) have.add(k.name.slice("cover:".length));
      cursor = page.list_complete ? undefined : page.cursor;
    } while (cursor);
    const wanted = (message.books || []).concat(message.reading ? [message.reading] : []);
    const needCovers = wanted.map((b) => b.key).filter((key) => !have.has(key));
    return json(200, { accepted: (message.books || []).length, needCovers });
  },
};
