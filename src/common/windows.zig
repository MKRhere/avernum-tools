//! The Win32 types and functions that the Zig code uses. They are declared
//! here rather than taken from std.os.windows, whose declarations change
//! between Zig versions; Win32 itself doesn't.

pub const BOOL = c_int;
pub const DWORD = u32;
pub const UINT = c_uint;
pub const HRESULT = c_long;
pub const HANDLE = *anyopaque;
pub const HMODULE = *opaque {};
pub const HINSTANCE = HMODULE;
pub const FARPROC = *const fn () callconv(.winapi) isize;
pub const ThreadProc = *const fn (?*anyopaque) callconv(.winapi) DWORD;

pub const INVALID_HANDLE_VALUE: HANDLE = @ptrFromInt(~@as(usize, 0));
pub const MAX_PATH = 260;
pub const E_FAIL: HRESULT = @bitCast(@as(u32, 0x80004005));

pub const DLL_PROCESS_ATTACH = 1;
pub const WAIT_OBJECT_0 = 0;
pub const ERROR_PIPE_CONNECTED = 535;
pub const PAGE_READWRITE = 0x04;
pub const PAGE_EXECUTE_READWRITE = 0x40;
pub const PIPE_ACCESS_DUPLEX = 0x3;
pub const PIPE_TYPE_BYTE = 0x0;
pub const PIPE_READMODE_BYTE = 0x0;
pub const PIPE_WAIT = 0x0;
pub const PIPE_REJECT_REMOTE_CLIENTS = 0x8;

pub const CRITICAL_SECTION = extern struct {
	debug_info: ?*anyopaque,
	lock_count: i32,
	recursion_count: i32,
	owning_thread: ?HANDLE,
	lock_semaphore: ?HANDLE,
	spin_count: usize,
};

pub extern "kernel32" fn CloseHandle(handle: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn ConnectNamedPipe(pipe: HANDLE, overlapped: ?*anyopaque) callconv(.winapi) BOOL;
pub extern "kernel32" fn CreateEventA(attributes: ?*anyopaque, manual_reset: BOOL, initial_state: BOOL, name: ?[*:0]const u8) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn CreateNamedPipeA(name: [*:0]const u8, open_mode: DWORD, pipe_mode: DWORD, max_instances: DWORD, out_buffer_size: DWORD, in_buffer_size: DWORD, default_timeout: DWORD, attributes: ?*anyopaque) callconv(.winapi) HANDLE;
pub extern "kernel32" fn CreateThread(attributes: ?*anyopaque, stack_size: usize, start: ThreadProc, parameter: ?*anyopaque, flags: DWORD, thread_id: ?*DWORD) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn DisableThreadLibraryCalls(module: HMODULE) callconv(.winapi) BOOL;
pub extern "kernel32" fn DisconnectNamedPipe(pipe: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn EnterCriticalSection(section: *CRITICAL_SECTION) callconv(.winapi) void;
pub extern "kernel32" fn FlushFileBuffers(file: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn FlushInstructionCache(process: HANDLE, address: ?*const anyopaque, size: usize) callconv(.winapi) BOOL;
pub extern "kernel32" fn FreeLibraryAndExitThread(module: HMODULE, exit_code: DWORD) callconv(.winapi) noreturn;
pub extern "kernel32" fn GetCurrentProcess() callconv(.winapi) HANDLE;
pub extern "kernel32" fn GetCurrentProcessId() callconv(.winapi) DWORD;
pub extern "kernel32" fn GetLastError() callconv(.winapi) DWORD;
pub extern "kernel32" fn GetModuleHandleA(name: ?[*:0]const u8) callconv(.winapi) ?HMODULE;
pub extern "kernel32" fn GetProcAddress(module: HMODULE, name: [*:0]const u8) callconv(.winapi) ?FARPROC;
pub extern "kernel32" fn GetSystemDirectoryA(buffer: [*]u8, size: UINT) callconv(.winapi) UINT;
pub extern "kernel32" fn GetTickCount() callconv(.winapi) DWORD;
pub extern "kernel32" fn InitializeCriticalSection(section: *CRITICAL_SECTION) callconv(.winapi) void;
pub extern "kernel32" fn LeaveCriticalSection(section: *CRITICAL_SECTION) callconv(.winapi) void;
pub extern "kernel32" fn LoadLibraryA(name: [*:0]const u8) callconv(.winapi) ?HMODULE;
pub extern "kernel32" fn ReadFile(file: HANDLE, buffer: [*]u8, size: DWORD, read: ?*DWORD, overlapped: ?*anyopaque) callconv(.winapi) BOOL;
pub extern "kernel32" fn ResetEvent(event: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn SetEvent(event: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn VirtualProtect(address: *anyopaque, size: usize, protection: DWORD, old_protection: *DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn WaitForSingleObject(handle: HANDLE, milliseconds: DWORD) callconv(.winapi) DWORD;
pub extern "kernel32" fn WriteFile(file: HANDLE, buffer: [*]const u8, size: DWORD, written: ?*DWORD, overlapped: ?*anyopaque) callconv(.winapi) BOOL;
