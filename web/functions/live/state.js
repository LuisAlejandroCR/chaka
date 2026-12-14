// state.js: GET /live/state, what the author's computer says now, for anybody. It takes nothing from the request, so a reader
// cannot leave anything here. Without a recent beat it says {"live":false} and nothing else: old data never looks like now.
// Differs from send.js, the route that only the key can write.
import { FORGET, HEADERS, OLD } from "../../relay/rules.js";

const answer = (text, status = 200) => new Response(text, { status, headers: { ...HEADERS, "Content-Type": "application/json" } });
const OFF = '{"live":false}';

export async function onRequest({ request, env, waitUntil }) {
  if (request.method !== "GET" && request.method !== "HEAD") return new Response(null, { status: 405, headers: { ...HEADERS, Allow: "GET, HEAD" } });
  if (!env.LIVE) return answer(OFF);
  try {
    const row = await env.LIVE.prepare("SELECT at, said FROM now WHERE id = 1").first();
    const age = row ? Date.now() - row.at : Infinity;
    if (age <= OLD) return answer(`{"live":true,"said":${row.said}}`);
    if (row && age > FORGET) waitUntil(env.LIVE.prepare("DELETE FROM now WHERE at = ?").bind(row.at).run());
    return answer(OFF);
  } catch (e) {
    console.error("live/state:", e.message);
    return answer(OFF, 503);
  }
}
