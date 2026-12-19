/*
 * The C interface of the hooks in hook.zig, for the C code of ddraw.dll and
 * the agent: hooks at the start of a game's functions that tell of each call,
 * before it runs and, when asked, after it returns. Two hooks on the same
 * function chain, the newer running first, and either can be removed first.
 * All the hooks must run on one thread.
 */
#ifndef HOOK_H
#define HOOK_H

#include <stddef.h>
#include <stdint.h>

struct hook {
	/*
	 * The function's address, its first bytes as the hook expects them, and
	 * how many: whole instructions that can run anywhere, 5 to 16 bytes. The
	 * function must be cdecl.
	 */
	uintptr_t function;
	unsigned char start[16];
	size_t length;
	/*
	 * Called as the function starts, with its stack: the return address, then
	 * the arguments. Returns whether to call exit when this call returns.
	 */
	int (*enter)(struct hook *hook, uint32_t *stack);
	/*
	 * Called as a call that enter asked for returns, with returned 1 and what
	 * the function returned in eax, or with returned 0 and result 0 for one
	 * that a jump left instead, found when a call it was inside returns. NULL
	 * for a hook that only needs enter.
	 */
	void (*exit)(struct hook *hook, int returned, uint32_t result);
	/* The user's, such as which kind of call the hook is for. */
	int data;
	/* Set by hook_install. */
	unsigned char saved[16];
	size_t saved_length;
	uintptr_t stub;
	int installed;
};

/*
 * Hooks the function, or chains to the hook whose jump it starts with.
 * Returns 0 when its first bytes are neither the expected ones nor a jump, or
 * when there is no memory for the hook.
 */
int hook_install(struct hook *hook);
/*
 * Puts back the bytes the hook replaced, if its jump is still the function's
 * first, and in any case makes its code a plain jump on, so that a hook chained
 * to it keeps working. A call that enter asked for and that hasn't returned
 * still calls exit.
 */
void hook_remove(struct hook *hook);

#endif
