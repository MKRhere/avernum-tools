/**
 * The one avernum-mcp.exe that the app runs. The game's agent takes a single
 * connection, so every client of the app shares this server: the app forwards
 * their calls to it with ids of its own.
 */
import type { Subprocess } from "bun";
import type { int } from "./types.ts";

/** A JSON-RPC 2.0 message: a request, a notification or a response. */
export type Message = {
	jsonrpc: "2.0";
	id?: string | int | null;
	method?: string;
	params?: any;
	result?: any;
	error?: { code: int; message: string; data?: unknown };
};

/** A tool as tools/list describes it. */
export type Tool = {
	name: string;
	description?: string;
	inputSchema: object;
};

/** What avernum-mcp.exe answers to initialize. */
export type ServerInfo = {
	protocolVersion: string;
	serverInfo: { name: string; version: string };
	instructions?: string;
};

/** The protocol version the app asks avernum-mcp.exe for. */
const protocol_version = "2025-06-18";

/** How long to wait before starting avernum-mcp.exe again after it exits. */
const restart_delay: int = 1000;

export class GameServer {
	info: ServerInfo | null = null;
	tools: Tool[] = [];
	/** Settles once the server has answered initialize and tools/list, for the process running now. */
	ready: Promise<void>;
	private child: Subprocess<"pipe", "pipe", "pipe"> | null = null;
	/** Whether the running process answered initialize; one that exits before then isn't started again. */
	private initialized = false;
	private pending = new Map<int, (message: Message) => void>();
	private next: int = 1;
	private stopping = false;
	private tools_changed = new Set<() => void>();

	constructor(private path: string, private game: string) {
		this.ready = this.start();
		// A failed start is reported to each caller that waits on ready.
		this.ready.catch(() => {});
	}

	/** Calls listener after the tool list has changed, as after reload_agent. */
	onToolsChanged(listener: () => void): void {
		this.tools_changed.add(listener);
	}

	/** Sends a request; response settles with the server's answer, or with an error if the server exits first. */
	send(method: string, params: unknown): { id: int; response: Promise<Message> } {
		const id = this.next++;
		const response = new Promise<Message>((resolve) => this.pending.set(id, resolve));

		if (!this.write({ jsonrpc: "2.0", id, method, params }))
			this.settle(id, failure(id, "avernum-mcp.exe isn't running"));
		return { id, response };
	}

	notify(method: string, params?: unknown): void {
		this.write({ jsonrpc: "2.0", method, params });
	}

	/**
	 * Cancels a request. avernum-mcp.exe drops a waiting watch call without
	 * answering it, so the response settles here as cancelled; a late answer
	 * to another call is ignored.
	 */
	cancel(id: int, reason?: string): void {
		if (!this.pending.has(id))
			return;
		this.notify("notifications/cancelled", { requestId: id, reason });
		this.settle(id, { jsonrpc: "2.0", id, error: { code: -32800, message: "cancelled" } });
	}

	stop(): void {
		this.stopping = true;
		this.child?.stdin.end();
	}

	private async start(): Promise<void> {
		const child = Bun.spawn([this.path, "--game", this.game], { stdin: "pipe", stdout: "pipe", stderr: "pipe" });

		this.child = child;
		this.initialized = false;
		this.read(child);
		this.readErrors(child);
		child.exited.then((code) => this.exited(child, code));

		const reply = await this.send("initialize", {
			protocolVersion: protocol_version,
			capabilities: {},
			clientInfo: { name: "avernum-tools-app", version: "1" },
		}).response;
		if (reply.error)
			throw new Error(`avernum-mcp.exe didn't initialize: ${reply.error.message}`);
		this.info = reply.result;
		this.initialized = true;
		this.notify("notifications/initialized");
		await this.fetchTools();
	}

	private async fetchTools(): Promise<void> {
		const reply = await this.send("tools/list", {}).response;

		if (reply.error)
			throw new Error(`avernum-mcp.exe didn't list its tools: ${reply.error.message}`);
		this.tools = reply.result.tools;
	}

	private write(message: Message): boolean {
		if (!this.child || this.child.exitCode !== null)
			return false;
		this.child.stdin.write(JSON.stringify(message) + "\n");
		this.child.stdin.flush();
		return true;
	}

	private async read(child: Subprocess<"pipe", "pipe", "pipe">): Promise<void> {
		const decoder = new TextDecoder();
		let buffered = "";

		for await (const chunk of child.stdout) {
			buffered += decoder.decode(chunk, { stream: true });
			let newline;
			while ((newline = buffered.indexOf("\n")) >= 0) {
				const line = buffered.slice(0, newline).trim();

				buffered = buffered.slice(newline + 1);
				if (line)
					this.receive(line);
			}
		}
	}

	private async readErrors(child: Subprocess<"pipe", "pipe", "pipe">): Promise<void> {
		const decoder = new TextDecoder();

		for await (const chunk of child.stderr)
			process.stderr.write(`avernum-mcp.exe: ${decoder.decode(chunk)}`);
	}

	private receive(line: string): void {
		let message: Message;

		try {
			message = JSON.parse(line);
		} catch {
			console.error(`avernum-mcp.exe wrote a line that isn't JSON: ${line.slice(0, 200)}`);
			return;
		}
		if (message.method === undefined && typeof message.id === "number") {
			this.settle(message.id, message);
		} else if (message.method === "notifications/tools/list_changed") {
			// The server also sends this when a client connects, whether or not the list changed.
			this.fetchTools().then(
				() => this.tools_changed.forEach((listener) => listener()),
				(error) => console.error(error.message),
			);
		}
	}

	private settle(id: int, message: Message): void {
		const resolve = this.pending.get(id);

		this.pending.delete(id);
		resolve?.(message);
	}

	private exited(child: Subprocess<"pipe", "pipe", "pipe">, code: int | null): void {
		if (child !== this.child)
			return;
		this.child = null;
		for (const id of [...this.pending.keys()])
			this.settle(id, failure(id, "avernum-mcp.exe exited"));
		if (this.stopping)
			return;
		if (!this.initialized) {
			console.error(`avernum-mcp.exe exited with code ${code} before it initialized`);
			return;
		}
		console.error(`avernum-mcp.exe exited with code ${code}; starting it again`);
		this.ready = Bun.sleep(restart_delay).then(() => this.start());
		this.ready.catch((error) => console.error(error.message));
	}
}

function failure(id: int, message: string): Message {
	return { jsonrpc: "2.0", id, error: { code: -32000, message } };
}
