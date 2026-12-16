/**
 * Every tool call that passes through the app, whoever made it. Each finished
 * call goes to a file of the day's calls, one JSON object per line, and to the
 * listeners, which the page will use.
 */
import { appendFileSync, mkdirSync } from "node:fs";
import { join } from "node:path";
import type { Message } from "./game-server.ts";
import type { epoch, int } from "./types.ts";

/** A tool call as the log records it. */
export type Call = {
	/** The call's number since the app started. */
	id: int;
	/** When the call started. */
	at: epoch;
	/** The client that made the call: its name from initialize and the start of its session id. */
	caller: string;
	tool: string;
	arguments: unknown;
	/** How long the call took; set when it ends. */
	ms?: int;
	/** The JSON-RPC error's message, or the text of a result marked isError. */
	error?: string;
	/** The tools/call result. */
	result?: any;
};

export type CallListener = (call: Call, ended: boolean) => void;

export class CallLog {
	private next: int = 1;
	private listeners = new Set<CallListener>();

	constructor(private folder: string) {
		mkdirSync(folder, { recursive: true });
	}

	/** Calls listener when a call starts and when it ends; returns a function that stops it. */
	subscribe(listener: CallListener): () => void {
		this.listeners.add(listener);
		return () => this.listeners.delete(listener);
	}

	begin(caller: string, tool: string, args: unknown): Call {
		const call: Call = { id: this.next++, at: Date.now(), caller, tool, arguments: args ?? {} };

		this.listeners.forEach((listener) => listener(call, false));
		return call;
	}

	end(call: Call, reply: Message): void {
		call.ms = Date.now() - call.at;
		if (reply.error) {
			call.error = reply.error.message;
		} else {
			call.result = reply.result;
			if (reply.result?.isError)
				call.error = text(reply.result);
		}
		this.listeners.forEach((listener) => listener(call, true));
		appendFileSync(join(this.folder, `calls-${day(call.at)}.jsonl`), JSON.stringify(withoutImages(call)) + "\n");
		console.log(`${time(call.at)}  ${call.caller}  ${call.tool}  ${call.ms} ms${call.error ? `  error: ${call.error.slice(0, 100)}` : ""}`);
	}
}

/** The text of a result's text parts. */
function text(result: any): string {
	return (result?.content ?? [])
		.filter((part: any) => part.type === "text")
		.map((part: any) => part.text)
		.join("\n");
}

/** The call with each image's data replaced by its size, which keeps the file readable. */
function withoutImages(call: Call): Call {
	if (!Array.isArray(call.result?.content))
		return call;
	const content = call.result.content.map((part: any) =>
		part.type === "image" ? { type: "image", mimeType: part.mimeType, bytes: Math.floor((part.data?.length ?? 0) * 3 / 4) } : part,
	);
	return { ...call, result: { ...call.result, content } };
}

function day(at: epoch): string {
	const date = new Date(at);
	return `${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())}`;
}

function time(at: epoch): string {
	const date = new Date(at);
	return `${pad(date.getHours())}:${pad(date.getMinutes())}:${pad(date.getSeconds())}`;
}

function pad(value: int): string {
	return String(value).padStart(2, "0");
}
