/**
 * The one avernum-mcp.exe that the app runs. The game's agent takes a single
 * connection, so every client of the app shares this server: the app forwards
 * their calls to it with ids of its own.
 *
 * The app runs a copy of the server and switches to a new build when the
 * original changes, so that zig build works while the app runs.
 */
import type { Subprocess } from "bun";
import { copyFileSync, readdirSync, statSync, unlinkSync } from "node:fs";
import { basename, dirname, join } from "node:path";
import type { epoch, int } from "./types.ts";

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

/** A request waiting for the server's answer. */
type Pending = {
	resolve: (message: Message) => void;
	/** Whether it is a watch call, which a switch to a new build doesn't wait for. */
	watch: boolean;
};

/** A file's size and time of last change, which tell one build from another. */
type Stamp = { size: int; changed: epoch };

type Child = Subprocess<"pipe", "pipe", "pipe">;

/** The protocol version the app asks avernum-mcp.exe for. */
const protocol_version = "2025-06-18";

/** How long to wait before starting avernum-mcp.exe again after it exits. */
const restart_delay: int = 1000;

/** How often the app looks at avernum-mcp.exe for a new build. */
const build_check_interval: int = 2000;

/** The longest a switch to a new build waits for the calls in progress, other than watch calls. */
const drain_limit: int = 60_000;

/** How long a server that is being replaced gets to exit after its input closes. */
const exit_limit: int = 5000;

export class GameServer {
	info: ServerInfo | null = null;
	tools: Tool[] = [];
	/** Settles once the server has answered initialize and tools/list, for the process running now. */
	ready: Promise<void>;
	private child: Child | null = null;
	/** The process that a switch to a new build is stopping. */
	private retiring: Child | null = null;
	/** Whether the running process answered initialize; one that exits before then isn't started again. */
	private initialized = false;
	private pending = new Map<int, Pending>();
	private next: int = 1;
	private stopping = false;
	private replacing = false;
	/** Whether a restart after the server exited is due; it copies the newest build itself. */
	private restarting = false;
	private tools_changed = new Set<() => void>();
	/** The build that the running copy was made from. */
	private copied: Stamp | null = null;
	/** The original at the last check, to tell when a build has finished writing it. */
	private seen: Stamp | null = null;

	constructor(private path: string, private game: string) {
		this.ready = this.start();
		// A failed start is reported to each caller that waits on ready.
		this.ready.catch(() => {});
		setInterval(() => this.checkBuild(), build_check_interval);
	}

	/** Calls listener after the tool list has changed, as after reload_agent or a new build. */
	onToolsChanged(listener: () => void): void {
		this.tools_changed.add(listener);
	}

	/** Sends a request; response settles with the server's answer, or with an error if the server exits first. */
	send(method: string, params: any): { id: int; response: Promise<Message> } {
		const id = this.next++;
		const watch = method === "tools/call" && params?.name === "watch";
		const response = new Promise<Message>((resolve) => this.pending.set(id, { resolve, watch }));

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
		const child = Bun.spawn([this.copy(), "--game", this.game], { stdin: "pipe", stdout: "pipe", stderr: "pipe" });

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

	/**
	 * Copies avernum-mcp.exe to a file of its own, which the app runs. Windows
	 * locks a running executable, so the copy leaves the original free for zig
	 * build. The copy goes in the same folder, because the server loads
	 * avernum-agent.dll from its own.
	 */
	private copy(): string {
		const folder = dirname(this.path);
		const prefix = `${basename(this.path, ".exe")}-app-`;

		// Copies from earlier runs. A copy that still runs is locked and stays.
		for (const name of readdirSync(folder)) {
			if (!name.startsWith(prefix) || !name.endsWith(".exe"))
				continue;
			try {
				unlinkSync(join(folder, name));
			} catch {
				// Still running.
			}
		}
		const copy = join(folder, `${prefix}${Date.now()}.exe`);
		this.copied = stamp(this.path);
		copyFileSync(this.path, copy);
		return copy;
	}

	/** Switches to a new build once avernum-mcp.exe has changed and then stayed the same for one check, so that the build has finished writing it. */
	private checkBuild(): void {
		const now = stamp(this.path);
		const settled = same(now, this.seen);

		this.seen = now;
		if (!this.replacing && !this.restarting && !this.stopping && settled && !same(now, this.copied))
			this.replace();
	}

	/**
	 * Replaces the running server with the new build. Calls that arrive
	 * meanwhile wait for the new server. Calls in progress finish first, except
	 * watch calls, which can wait an hour; those end with an error that says to
	 * call again.
	 */
	private async replace(): Promise<void> {
		const previous = this.info?.serverInfo.version ?? "none";
		let release!: () => void;
		const retired = new Promise<void>((resolve) => (release = resolve));

		this.replacing = true;
		this.ready = retired.then(() => this.start());
		this.ready.catch((error) => console.error(error.message));
		const started = Date.now();
		while ([...this.pending.values()].some((call) => !call.watch) && Date.now() - started < drain_limit)
			await Bun.sleep(100);
		await this.retire();
		release();
		try {
			await this.ready;
			console.log(`avernum-mcp.exe changed: build ${previous} replaced by ${this.info?.serverInfo.version}`);
		} catch {
			// The catch above has reported it.
		}
		this.replacing = false;
	}

	/** Stops the running server for a new build; exited ends its calls in progress. */
	private async retire(): Promise<void> {
		const child = this.child;

		if (!child)
			return;
		this.retiring = child;
		child.stdin.end();
		await Promise.race([child.exited, Bun.sleep(exit_limit)]);
		if (child.exitCode === null) {
			child.kill();
			await child.exited;
		}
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

	private async read(child: Child): Promise<void> {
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

	private async readErrors(child: Child): Promise<void> {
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
		const call = this.pending.get(id);

		this.pending.delete(id);
		call?.resolve(message);
	}

	private exited(child: Child, code: int | null): void {
		if (child !== this.child)
			return;
		const replaced = child === this.retiring;

		this.child = null;
		for (const id of [...this.pending.keys()])
			this.settle(id, failure(id, replaced ? "avernum-mcp.exe was replaced by a new build; call again" : "avernum-mcp.exe exited"));
		if (this.stopping || replaced)
			return;
		if (!this.initialized) {
			console.error(`avernum-mcp.exe exited with code ${code} before it initialized`);
			return;
		}
		console.error(`avernum-mcp.exe exited with code ${code}; starting it again`);
		this.restarting = true;
		this.ready = Bun.sleep(restart_delay).then(() => {
			this.restarting = false;
			return this.start();
		});
		this.ready.catch((error) => console.error(error.message));
	}
}

function failure(id: int, message: string): Message {
	return { jsonrpc: "2.0", id, error: { code: -32000, message } };
}

function stamp(path: string): Stamp | null {
	try {
		const stats = statSync(path);
		return { size: stats.size, changed: stats.mtimeMs };
	} catch {
		// zig build may be writing it.
		return null;
	}
}

function same(a: Stamp | null, b: Stamp | null): boolean {
	return a !== null && b !== null && a.size === b.size && a.changed === b.changed;
}
