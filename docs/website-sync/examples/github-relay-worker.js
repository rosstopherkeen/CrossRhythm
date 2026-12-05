// Relay from CrossRhythm Website Sync to a GitHub Action.
//
// GitHub's repository_dispatch API needs its own request body
// ({ event_type, client_payload }) and a GitHub token, so the reader cannot
// call it directly. This Worker accepts the reader's message, checks the
// reader's token, and forwards it. github-books-workflow.yml then commits
// books.json to the repository.
//
// Setup (Cloudflare Worker secrets):
//   SYNC_TOKEN    the token you put on the reader (made only for this)
//   GITHUB_TOKEN  a fine-grained token for ONE repository with
//                 "Contents: read and write" only. It stays in the Worker;
//                 never put it on the reader.
//   GITHUB_REPO   owner/name
//
// Covers are not relayed (client_payload is limited to about 64 KB): the
// Worker never asks for them.

const SCHEMA = "crossrhythm.books/1";

const json = (status, body) =>
  new Response(JSON.stringify(body), { status, headers: { "Content-Type": "application/json" } });

export default {
  async fetch(request, env) {
    if (request.method !== "POST") return json(405, { error: "POST only" });
    if (request.headers.get("Authorization") !== `Bearer ${env.SYNC_TOKEN}`) {
      return json(401, { error: "bad token" });
    }
    if ((request.headers.get("Content-Type") || "").startsWith("image/")) {
      return json(200, { ok: true });  // covers are not relayed
    }

    let message;
    try {
      message = await request.json();
    } catch {
      return json(400, { error: "not JSON" });
    }
    if (message.schema !== SCHEMA) return json(400, { error: "unknown schema" });

    const response = await fetch(`https://api.github.com/repos/${env.GITHUB_REPO}/dispatches`, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${env.GITHUB_TOKEN}`,
        Accept: "application/vnd.github+json",
        "User-Agent": "crossrhythm-relay",
      },
      body: JSON.stringify({ event_type: "crossrhythm-books", client_payload: { message } }),
    });
    if (!response.ok) return json(502, { error: `GitHub ${response.status}` });
    return json(200, { accepted: (message.books || []).length, needCovers: [] });
  },
};
