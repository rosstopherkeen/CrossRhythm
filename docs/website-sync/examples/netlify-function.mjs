// CrossRhythm Website Sync receiver as a Netlify Function, storing in
// Netlify Blobs.
//
// Setup:
//   1. Save as netlify/functions/books.mjs and `npm install @netlify/blobs`.
//   2. Set the environment variable SYNC_TOKEN and use the same value as the
//      site's Token on the reader.
//   3. Site URL: https://<your-site>.netlify.app/.netlify/functions/books
//
// Your pages read the list with getStore("crossrhythm").get("books.json").

import { getStore } from "@netlify/blobs";

const SCHEMA = "crossrhythm.books/1";

const json = (status, body) =>
  new Response(JSON.stringify(body), { status, headers: { "Content-Type": "application/json" } });

const sameBook = (a, b) =>
  a.key === b.key || (a.title === b.title && (a.author || "") === (b.author || ""));

export default async (request) => {
  if (request.method !== "POST") return json(405, { error: "POST only" });
  if (request.headers.get("Authorization") !== `Bearer ${process.env.SYNC_TOKEN}`) {
    return json(401, { error: "bad token" });
  }

  const store = getStore("crossrhythm");
  const type = request.headers.get("Content-Type") || "";

  if (type.startsWith("image/")) {
    const key = request.headers.get("X-Book-Key");
    if (!/^[0-9a-f]{16}$/.test(key || "")) return json(400, { error: "bad key" });
    await store.set(`covers/${key}`, await request.arrayBuffer(), { metadata: { type } });
    return json(200, { ok: true });
  }

  let message;
  try {
    message = await request.json();
  } catch {
    return json(400, { error: "not JSON" });
  }
  if (message.schema !== SCHEMA) return json(400, { error: "unknown schema" });

  const stored = (await store.get("books.json", { type: "json" })) || { books: [] };
  const books = stored.books;
  for (const incoming of message.books || []) {
    const i = books.findIndex((b) => sameBook(b, incoming));
    if (i >= 0) books[i] = { ...books[i], ...incoming };
    else books.push(incoming);
  }
  books.sort((a, b) => (b.finished || "").localeCompare(a.finished || ""));
  await store.setJSON("books.json", { books, reading: message.reading || null, updatedAt: message.sentAt || null });

  const { blobs } = await store.list({ prefix: "covers/" });
  const have = new Set(blobs.map((b) => b.key.slice("covers/".length)));
  const wanted = (message.books || []).concat(message.reading ? [message.reading] : []);
  const needCovers = wanted.map((b) => b.key).filter((key) => !have.has(key));
  return json(200, { accepted: (message.books || []).length, needCovers });
};
