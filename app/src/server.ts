/**
 * The Avernum Tools app: it runs avernum-mcp.exe and serves its tools over
 * MCP HTTP at /mcp, logging every call.
 *
 * bun src/server.ts [--game 3] [--port 8333] [--server <avernum-mcp.exe>] [--data <folder>]
 */
import { join } from "node:path";
import { parseArgs } from "node:util";
import { GameServer } from "./game-server.ts";
import { CallLog } from "./log.ts";
import { McpEndpoint } from "./mcp-http.ts";

const app = join(import.meta.dir, "..");
const { values } = parseArgs({
	args: Bun.argv.slice(2),
	options: {
		game: { type: "string", default: "3" },
		port: { type: "string", default: "8333" },
		server: { type: "string", default: join(app, "..", "zig-out", "bin", "avernum-mcp.exe") },
		data: { type: "string", default: join(app, "data") },
	},
});

const game = new GameServer(values.server, values.game);
const log = new CallLog(values.data);
const mcp = new McpEndpoint(game, log);

const server = Bun.serve({
	// Only this computer reaches the app; a tunnel brings it to other devices.
	hostname: "127.0.0.1",
	port: Number(values.port),
	routes: {
		"/mcp": (request, server) => mcp.handle(request, server),
	},
	fetch: () => new Response("not found", { status: 404 }),
});

console.log(`Avernum ${values.game} tools at http://127.0.0.1:${server.port}/mcp`);

process.on("SIGINT", () => {
	game.stop();
	process.exit(0);
});
