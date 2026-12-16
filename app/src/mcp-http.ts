/**
 * MCP over HTTP (the Streamable HTTP transport) at /mcp, for Claude Code and the
 * in-app agent. The app answers initialize and tools/list from what
 * avernum-mcp.exe told it, and forwards tools/call with ids of its own, so that
 * several clients can share the one server.
 */
import type { Server } from "bun";
import type { GameServer, Message } from "./game-server.ts";
import type { CallLog } from "./log.ts";
import type { int } from "./types.ts";

/** The protocol versions the app speaks, newest first: the same as avernum-mcp.exe's. */
const versions = ["2025-06-18", "2025-03-26", "2024-11-05"];

/**
 * How often a call that asked for progress hears from the app while it waits,
 * and an open stream gets a comment. Claude Code fails an HTTP call that sends
 * nothing for five minutes, and a watch call can wait an hour.
 */
const keepalive_interval: int = 30_000;

type Session = {
	id: string;
	/** The client's name from initialize, with the start of the session id. */
	caller: string;
	/** The server's id for each call in progress, by the client's id as JSON. */
	calls: Map<string, int>;
	/** The streams that GET /mcp opened, which carry the app's notifications. */
	streams: Set<ReadableStreamDefaultController<Uint8Array>>;
};

const local_hosts = new Set(["127.0.0.1", "localhost", "[::1]"]);
const event_stream_headers = { "Content-Type": "text/event-stream", "Cache-Control": "no-cache" };
const encoder = new TextEncoder();

export class McpEndpoint {
	private sessions = new Map<string, Session>();
	/** Requests without a session id, as from curl, share this session. */
	private anonymous: Session = { id: "", caller: "unknown", calls: new Map(), streams: new Set() };

	constructor(private game: GameServer, private log: CallLog) {
		game.onToolsChanged(() => this.broadcast({ jsonrpc: "2.0", method: "notifications/tools/list_changed" }));
		setInterval(() => this.keepStreamsOpen(), keepalive_interval);
	}

	handle(request: Request, server: Server<unknown>): Response | Promise<Response> {
		// The endpoint answers only this computer's clients, not a page that another site points at it.
		if (!local(request))
			return new Response("forbidden", { status: 403 });
		// A watch call can wait up to an hour.
		server.timeout(request, 0);
		switch (request.method) {
		case "POST":
			return this.post(request);
		case "GET":
			return this.open(request);
		case "DELETE":
			return this.close(request);
		default:
			return new Response(null, { status: 405, headers: { Allow: "GET, POST, DELETE" } });
		}
	}

	private async post(request: Request): Promise<Response> {
		let body: any;

		try {
			body = await request.json();
		} catch {
			return json(error(null, -32700, "parse error"), 400);
		}
		const messages: Message[] = Array.isArray(body) ? body : [body];
		const first = messages[0];

		if (!Array.isArray(body) && first?.method === "initialize")
			return this.initialize(first);
		const header = request.headers.get("mcp-session-id");
		const session = header ? this.sessions.get(header) : this.anonymous;
		if (!session)
			return json(error(null, -32001, "session not found"), 404);

		const requests = messages.filter((message) => message.method !== undefined && message.id !== undefined && message.id !== null);
		for (const message of messages) {
			if (message.method !== undefined && (message.id === undefined || message.id === null))
				this.notification(session, message);
		}
		// Notifications and the client's responses get no answer.
		if (requests.length === 0)
			return new Response(null, { status: 202 });
		if (first && !Array.isArray(body) && first.method === "tools/call" && first.params?._meta?.progressToken !== undefined &&
			accepts(request, "text/event-stream"))
			return this.callWithProgress(session, first);
		const replies = await Promise.all(requests.map((message) => this.answer(session, message)));
		return json(Array.isArray(body) ? replies : replies[0]);
	}

	private async initialize(message: Message): Promise<Response> {
		try {
			await this.game.ready;
		} catch (failure) {
			return json(error(message.id, -32000, (failure as Error).message));
		}
		const info = this.game.info!;
		const requested = message.params?.protocolVersion;
		const id = crypto.randomUUID();
		const name = message.params?.clientInfo?.name ?? "client";

		this.sessions.set(id, { id, caller: `${name} ${id.slice(0, 4)}`, calls: new Map(), streams: new Set() });
		return json({
			jsonrpc: "2.0",
			id: message.id,
			result: {
				protocolVersion: versions.includes(requested) ? requested : versions[0],
				capabilities: { tools: { listChanged: true } },
				serverInfo: info.serverInfo,
				instructions: info.instructions,
			},
		}, 200, { "Mcp-Session-Id": id });
	}

	private async answer(session: Session, message: Message): Promise<Message> {
		switch (message.method) {
		case "ping":
			return { jsonrpc: "2.0", id: message.id, result: {} };
		case "tools/list":
			try {
				await this.game.ready;
			} catch (failure) {
				return error(message.id, -32000, (failure as Error).message);
			}
			return { jsonrpc: "2.0", id: message.id, result: { tools: this.game.tools } };
		case "tools/call":
			return this.call(session, message);
		default:
			return error(message.id, -32601, "method not found");
		}
	}

	private async call(session: Session, message: Message): Promise<Message> {
		const entry = this.log.begin(session.caller, String(message.params?.name ?? ""), message.params?.arguments);
		const key = JSON.stringify(message.id);
		let reply: Message;

		try {
			await this.game.ready;
			const sent = this.game.send("tools/call", { name: message.params?.name, arguments: message.params?.arguments ?? {} });
			session.calls.set(key, sent.id);
			reply = await sent.response;
		} catch (failure) {
			reply = error(null, -32000, (failure as Error).message);
		}
		session.calls.delete(key);
		this.log.end(entry, reply);
		return reply.error
			? { jsonrpc: "2.0", id: message.id, error: reply.error }
			: { jsonrpc: "2.0", id: message.id, result: reply.result };
	}

	/** Answers a call on an event stream, with progress notifications until its result, so that a long watch isn't taken for a dead call. */
	private callWithProgress(session: Session, message: Message): Response {
		const token = message.params._meta.progressToken;
		let timer: Timer | undefined;
		const stream = new ReadableStream<Uint8Array>({
			start: async (controller) => {
				const started = Date.now();

				timer = setInterval(() => send(controller, {
					jsonrpc: "2.0",
					method: "notifications/progress",
					params: { progressToken: token, progress: Math.floor((Date.now() - started) / 1000) },
				}), keepalive_interval);
				const reply = await this.call(session, message);
				clearInterval(timer);
				send(controller, reply);
				try {
					controller.close();
				} catch {
					// The client has gone.
				}
			},
			cancel: () => clearInterval(timer),
		});
		return new Response(stream, { headers: event_stream_headers });
	}

	private notification(session: Session, message: Message): void {
		if (message.method !== "notifications/cancelled")
			return;
		const id = session.calls.get(JSON.stringify(message.params?.requestId));
		if (id !== undefined)
			this.game.cancel(id, message.params?.reason);
	}

	/** GET /mcp: a stream for the app's notifications to the session. */
	private open(request: Request): Response {
		const header = request.headers.get("mcp-session-id");
		const session = header ? this.sessions.get(header) : this.anonymous;
		if (!session)
			return new Response("session not found", { status: 404 });
		let opened: ReadableStreamDefaultController<Uint8Array> | undefined;
		const stream = new ReadableStream<Uint8Array>({
			start: (controller) => {
				opened = controller;
				session.streams.add(controller);
				controller.enqueue(encoder.encode(": open\n\n"));
			},
			cancel: () => {
				if (opened)
					session.streams.delete(opened);
			},
		});
		return new Response(stream, { headers: event_stream_headers });
	}

	/** DELETE /mcp: the client ends its session, and its calls in progress are cancelled. */
	private close(request: Request): Response {
		const header = request.headers.get("mcp-session-id");
		const session = header ? this.sessions.get(header) : undefined;
		if (!session)
			return new Response(null, { status: 404 });
		this.sessions.delete(session.id);
		for (const id of session.calls.values())
			this.game.cancel(id, "the client ended its session");
		for (const controller of session.streams) {
			try {
				controller.close();
			} catch {
				// Already closed.
			}
		}
		return new Response(null, { status: 200 });
	}

	private broadcast(message: Message): void {
		for (const session of [this.anonymous, ...this.sessions.values()]) {
			for (const controller of session.streams) {
				if (!send(controller, message))
					session.streams.delete(controller);
			}
		}
	}

	private keepStreamsOpen(): void {
		for (const session of [this.anonymous, ...this.sessions.values()]) {
			for (const controller of session.streams) {
				try {
					controller.enqueue(encoder.encode(": keepalive\n\n"));
				} catch {
					session.streams.delete(controller);
				}
			}
		}
	}
}

/** Whether the request comes to a local address and, from a page, from a local page. */
function local(request: Request): boolean {
	if (!local_hosts.has(new URL(request.url).hostname))
		return false;
	const origin = request.headers.get("origin");
	if (!origin)
		return true;
	try {
		return local_hosts.has(new URL(origin).hostname);
	} catch {
		return false;
	}
}

function accepts(request: Request, type: string): boolean {
	return (request.headers.get("accept") ?? "").includes(type);
}

function json(body: unknown, status: int = 200, headers: Record<string, string> = {}): Response {
	return new Response(JSON.stringify(body), { status, headers: { "Content-Type": "application/json", ...headers } });
}

function error(id: Message["id"], code: int, message: string): Message {
	return { jsonrpc: "2.0", id: id ?? null, error: { code, message } };
}

/** Sends a message as an event; false if the stream has closed. */
function send(controller: ReadableStreamDefaultController<Uint8Array>, message: Message): boolean {
	try {
		controller.enqueue(encoder.encode(`event: message\ndata: ${JSON.stringify(message)}\n\n`));
		return true;
	} catch {
		return false;
	}
}
