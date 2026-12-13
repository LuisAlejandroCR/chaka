// send.js: POST /live/send, where the author's computer (web/share.py) leaves what QNX says now. Only who has the key can write.
// It answers with a number and never with a text: nothing travels back to that computer, and nothing at all to the car.
// Differs from state.js, the route that everybody can read.
import { GAP, HEADERS, MAX, OLD, readMessage, sameKey } from "../../relay/rules.js";

const only = (status, more) => new Response(null, { status, headers: { ...HEADERS, ...more } });

export async function onRequest({ request, env }) {
  if (request.method !== "POST") return only(405, { Allow: "POST" });
  const key = env.CHAKA_LIVE_KEY ?? "", given = (request.headers.get("Authorization") ?? "").replace(/^Bearer /, "");
  if (key.length < 32 || !env.LIVE) return only(503);  // not set up yet: closed, and not open
  if (!await sameKey(given, key)) return only(401);
  const size = request.headers.get("Content-Length");
  if (size === null) return only(411);
  if (!(Number(size) <= MAX)) return only(413);
  const said = readMessage(await request.text());
  if (!said) return only(400);
  try {
    if (said.end) {
      await env.LIVE.prepare("DELETE FROM now WHERE session = ?").bind(said.session).run();
      return only(204);
    }
    // One sender at a time, and not too often. The rule is inside the write, so two that come together cannot both pass.
    const at = Date.now();
    const { meta } = await env.LIVE.prepare(
      "INSERT INTO now (id, at, session, said) VALUES (1, ?1, ?2, ?3) ON CONFLICT (id) DO UPDATE SET at = ?1, session = ?2, said = ?3 "
      + "WHERE (now.session = ?2 AND now.at <= ?1 - ?4) OR now.at < ?1 - ?5",
    ).bind(at, said.session, JSON.stringify(said), GAP, OLD).run();
    if (meta.changes) return only(204);
    const row = await env.LIVE.prepare("SELECT session FROM now WHERE id = 1").first();
    return only(row && row.session !== said.session ? 409 : 429);
  } catch (e) {
    console.error("live/send:", e.message);
    return only(503);
  }
}
