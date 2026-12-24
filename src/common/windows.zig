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
pub const HWND = *opaque {};
pub const HDC = *opaque {};
pub const HGDIOBJ = *opaque {};
pub const HBITMAP = HGDIOBJ;
pub const HGLOBAL = *anyopaque;
pub const FARPROC = *const fn () callconv(.winapi) isize;
pub const ThreadProc = *const fn (?*anyopaque) callconv(.winapi) DWORD;
pub const WindowEnumProc = *const fn (HWND, isize) callconv(.winapi) BOOL;
pub const WNDPROC = *const fn (HWND, UINT, usize, isize) callconv(.winapi) isize;
pub const HMONITOR = *opaque {};
pub const HCURSOR = *opaque {};
pub const HGLRC = *opaque {};

pub const WS_POPUP: DWORD = 0x80000000;
pub const WS_VISIBLE: DWORD = 0x10000000;
pub const WS_CLIPCHILDREN: DWORD = 0x02000000;
pub const WS_OVERLAPPEDWINDOW: DWORD = 0x00CF0000;
pub const GWL_STYLE: c_int = -16;
pub const GWL_WNDPROC: c_int = -4;
pub const SWP_NOZORDER = 0x0004;
pub const SWP_NOACTIVATE = 0x0010;
pub const SWP_FRAMECHANGED = 0x0020;
pub const MONITOR_DEFAULTTONEAREST = 2;
pub const GA_ROOT = 2;
pub const WM_SIZE = 0x0005;
pub const WM_ACTIVATE = 0x0006;
pub const WM_KILLFOCUS = 0x0008;
pub const WM_PAINT = 0x000F;
pub const WM_ACTIVATEAPP = 0x001C;
pub const WM_SETCURSOR = 0x0020;
pub const WM_GETMINMAXINFO = 0x0024;
pub const WM_KEYDOWN = 0x0100;
pub const WM_SIZING = 0x0214;
pub const WA_INACTIVE = 0;
pub const HTCLIENT = 1;
pub const IDC_ARROW: usize = 32512;
pub const VK_F11 = 0x7A;
pub const SIZE_MINIMIZED = 1;
pub const WMSZ_LEFT = 1;
pub const WMSZ_TOP = 3;
pub const WMSZ_TOPLEFT = 4;
pub const WMSZ_TOPRIGHT = 5;
pub const WMSZ_BOTTOM = 6;
pub const WMSZ_BOTTOMLEFT = 7;

pub const MINMAXINFO = extern struct {
	reserved: POINT,
	max_size: POINT,
	max_position: POINT,
	min_track_size: POINT,
	max_track_size: POINT,
};

pub const MONITORINFO = extern struct {
	size: DWORD = @sizeOf(MONITORINFO),
	monitor: RECT = .{},
	work: RECT = .{},
	flags: DWORD = 0,
};

pub const INVALID_HANDLE_VALUE: HANDLE = @ptrFromInt(~@as(usize, 0));
pub const MAX_PATH = 260;
pub const S_OK: HRESULT = 0;
pub const E_FAIL: HRESULT = @bitCast(@as(u32, 0x80004005));

pub const DLL_PROCESS_ATTACH = 1;
pub const INFINITE: DWORD = 0xFFFFFFFF;
/// The system's code page, for MultiByteToWideChar and WideCharToMultiByte.
pub const CP_ACP = 0;
pub const WAIT_OBJECT_0 = 0;
pub const WAIT_ABANDONED = 0x80;
pub const ERROR_FILE_NOT_FOUND = 2;
pub const ERROR_PIPE_BUSY = 231;
pub const ERROR_PIPE_CONNECTED = 535;
pub const ERROR_IO_PENDING = 997;
pub const GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS = 0x4;
pub const FILE_FLAG_FIRST_PIPE_INSTANCE = 0x00080000;
pub const FILE_FLAG_OVERLAPPED = 0x40000000;
pub const PAGE_READWRITE = 0x04;
pub const PAGE_EXECUTE_READWRITE = 0x40;
pub const MEM_COMMIT = 0x1000;
pub const MEM_RESERVE = 0x2000;
pub const MEM_RELEASE = 0x8000;
pub const PIPE_ACCESS_DUPLEX = 0x3;
pub const PIPE_TYPE_BYTE = 0x0;
pub const PIPE_READMODE_BYTE = 0x0;
pub const PIPE_WAIT = 0x0;
pub const PIPE_REJECT_REMOTE_CLIENTS = 0x8;
pub const PIPE_UNLIMITED_INSTANCES = 255;
pub const GENERIC_READ = 0x80000000;
pub const GENERIC_WRITE = 0x40000000;
pub const CREATE_ALWAYS = 2;
pub const OPEN_EXISTING = 3;
pub const STD_INPUT_HANDLE: DWORD = @bitCast(@as(i32, -10));
pub const STD_OUTPUT_HANDLE: DWORD = @bitCast(@as(i32, -11));
pub const STD_ERROR_HANDLE: DWORD = @bitCast(@as(i32, -12));
pub const ENABLE_VIRTUAL_TERMINAL_PROCESSING = 0x4;
pub const PROCESS_CREATE_THREAD = 0x0002;
pub const PROCESS_VM_OPERATION = 0x0008;
pub const PROCESS_VM_READ = 0x0010;
pub const PROCESS_VM_WRITE = 0x0020;
pub const PROCESS_QUERY_INFORMATION = 0x0400;
pub const PROCESS_QUERY_LIMITED_INFORMATION = 0x1000;
pub const SYNCHRONIZE = 0x00100000;
/// What CompareStringOrdinal returns for equal strings.
pub const CSTR_EQUAL = 2;
pub const DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2: isize = -4;
pub const DISP_CHANGE_SUCCESSFUL = 0;
pub const PW_CLIENTONLY = 0x1;
pub const PW_RENDERFULLCONTENT = 0x2;
pub const SRCCOPY = 0x00CC0020;
pub const COLORONCOLOR = 3;
pub const HALFTONE = 4;
pub const BI_RGB = 0;
pub const DIB_RGB_COLORS = 0;

pub const CRITICAL_SECTION = extern struct {
	debug_info: ?*anyopaque,
	lock_count: i32,
	recursion_count: i32,
	owning_thread: ?HANDLE,
	lock_semaphore: ?HANDLE,
	spin_count: usize,
};

pub const POINT = extern struct {
	x: i32 = 0,
	y: i32 = 0,
};

pub const RECT = extern struct {
	left: i32 = 0,
	top: i32 = 0,
	right: i32 = 0,
	bottom: i32 = 0,
};

pub const COORD = extern struct {
	x: i16,
	y: i16,
};

pub const SMALL_RECT = extern struct {
	left: i16,
	top: i16,
	right: i16,
	bottom: i16,
};

pub const CONSOLE_SCREEN_BUFFER_INFO = extern struct {
	size: COORD,
	cursor: COORD,
	attributes: u16,
	window: SMALL_RECT,
	largest_window: COORD,
};

pub const OVERLAPPED = extern struct {
	internal: usize = 0,
	internal_high: usize = 0,
	offset: DWORD = 0,
	offset_high: DWORD = 0,
	event: ?HANDLE = null,
};

pub const FILETIME = extern struct {
	low: u32,
	high: u32,
};

pub const SYSTEMTIME = extern struct {
	year: u16,
	month: u16,
	day_of_week: u16,
	day: u16,
	hour: u16,
	minute: u16,
	second: u16,
	milliseconds: u16,
};

pub const WIN32_FIND_DATAW = extern struct {
	file_attributes: DWORD,
	creation_time: FILETIME,
	last_access_time: FILETIME,
	last_write_time: FILETIME,
	file_size_high: DWORD,
	file_size_low: DWORD,
	reserved0: DWORD,
	reserved1: DWORD,
	file_name: [MAX_PATH]u16,
	alternate_file_name: [14]u16,
};

pub const STARTUPINFOW = extern struct {
	cb: DWORD = @sizeOf(STARTUPINFOW),
	reserved: ?[*:0]u16 = null,
	desktop: ?[*:0]u16 = null,
	title: ?[*:0]u16 = null,
	x: DWORD = 0,
	y: DWORD = 0,
	x_size: DWORD = 0,
	y_size: DWORD = 0,
	x_count_chars: DWORD = 0,
	y_count_chars: DWORD = 0,
	fill_attribute: DWORD = 0,
	flags: DWORD = 0,
	show_window: u16 = 0,
	reserved2_size: u16 = 0,
	reserved2: ?*u8 = null,
	std_input: ?HANDLE = null,
	std_output: ?HANDLE = null,
	std_error: ?HANDLE = null,
};

pub const PROCESS_INFORMATION = extern struct {
	process: HANDLE,
	thread: HANDLE,
	process_id: DWORD,
	thread_id: DWORD,
};

pub const BITMAPINFOHEADER = extern struct {
	size: DWORD = @sizeOf(BITMAPINFOHEADER),
	width: i32,
	height: i32,
	planes: u16 = 1,
	bit_count: u16,
	compression: DWORD = BI_RGB,
	size_image: DWORD = 0,
	x_pels_per_meter: i32 = 0,
	y_pels_per_meter: i32 = 0,
	clr_used: DWORD = 0,
	clr_important: DWORD = 0,
};

pub const BITMAPINFO = extern struct {
	header: BITMAPINFOHEADER,
	colors: [1]u32 = .{0},
};

/// The part of IStream that the server uses: Release is method 2 and Stat method 12.
pub const IStream = extern struct {
	vtable: *const [14]*const anyopaque,
};

pub const STATSTG = extern struct {
	name: ?[*:0]u16,
	type: DWORD,
	size: u64,
	modification_time: FILETIME,
	creation_time: FILETIME,
	access_time: FILETIME,
	mode: DWORD,
	locks_supported: DWORD,
	clsid: GUID,
	state_bits: DWORD,
	reserved: DWORD,
};

pub const STATFLAG_NONAME = 1;

pub const GUID = extern struct {
	data1: u32,
	data2: u16,
	data3: u16,
	data4: [8]u8,
};

pub extern "kernel32" fn CloseHandle(handle: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn CopyFileW(existing: [*:0]const u16, new: [*:0]const u16, fail_if_exists: BOOL) callconv(.winapi) BOOL;
pub extern "kernel32" fn CreateDirectoryW(path: [*:0]const u16, attributes: ?*anyopaque) callconv(.winapi) BOOL;
pub extern "kernel32" fn CreateFileW(name: [*:0]const u16, access: DWORD, share_mode: DWORD, attributes: ?*anyopaque, disposition: DWORD, flags: DWORD, template: ?HANDLE) callconv(.winapi) HANDLE;
pub extern "kernel32" fn CreateProcessW(application: ?[*:0]const u16, command_line: ?[*:0]u16, process_attributes: ?*anyopaque, thread_attributes: ?*anyopaque, inherit_handles: BOOL, flags: DWORD, environment: ?*anyopaque, directory: ?[*:0]const u16, startup: *STARTUPINFOW, information: *PROCESS_INFORMATION) callconv(.winapi) BOOL;
pub extern "kernel32" fn CreateRemoteThread(process: HANDLE, attributes: ?*anyopaque, stack_size: usize, start: *const anyopaque, parameter: ?*anyopaque, flags: DWORD, thread_id: ?*DWORD) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn DeleteFileW(name: [*:0]const u16) callconv(.winapi) BOOL;
pub extern "kernel32" fn FindClose(search: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn FindFirstFileW(pattern: [*:0]const u16, found: *WIN32_FIND_DATAW) callconv(.winapi) HANDLE;
pub extern "kernel32" fn FindNextFileW(search: HANDLE, found: *WIN32_FIND_DATAW) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetConsoleMode(console: HANDLE, mode: *DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn SetConsoleMode(console: HANDLE, mode: DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetConsoleScreenBufferInfo(console: HANDLE, info: *CONSOLE_SCREEN_BUFFER_INFO) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetLocalTime(time: *SYSTEMTIME) callconv(.winapi) void;
pub extern "kernel32" fn WriteConsoleW(console: HANDLE, text: [*]const u16, length: DWORD, written: ?*DWORD, reserved: ?*anyopaque) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetEnvironmentVariableW(name: [*:0]const u16, buffer: [*]u16, size: DWORD) callconv(.winapi) DWORD;
pub extern "kernel32" fn GetExitCodeThread(thread: HANDLE, code: *DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetModuleFileNameW(module: ?HMODULE, name: [*]u16, size: DWORD) callconv(.winapi) DWORD;
pub extern "kernel32" fn MultiByteToWideChar(code_page: UINT, flags: DWORD, text: [*]const u8, length: c_int, wide: ?[*]u16, wide_length: c_int) callconv(.winapi) c_int;
pub extern "kernel32" fn WideCharToMultiByte(code_page: UINT, flags: DWORD, wide: [*]const u16, length: c_int, text: ?[*]u8, text_length: c_int, default_character: ?[*:0]const u8, used_default: ?*BOOL) callconv(.winapi) c_int;
pub extern "kernel32" fn GetStdHandle(which: DWORD) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn GlobalLock(memory: HGLOBAL) callconv(.winapi) ?[*]u8;
pub extern "kernel32" fn GlobalUnlock(memory: HGLOBAL) callconv(.winapi) BOOL;
pub extern "kernel32" fn OpenProcess(access: DWORD, inherit: BOOL, process_id: DWORD) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn QueryFullProcessImageNameW(process: HANDLE, flags: DWORD, name: [*]u16, size: *DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetFullPathNameW(name: [*:0]const u16, length: DWORD, buffer: [*]u16, file_part: ?*?[*]u16) callconv(.winapi) DWORD;
pub extern "kernel32" fn CompareStringOrdinal(first: [*]const u16, first_length: c_int, second: [*]const u16, second_length: c_int, ignore_case: BOOL) callconv(.winapi) c_int;
pub extern "kernel32" fn Sleep(milliseconds: DWORD) callconv(.winapi) void;
pub extern "kernel32" fn VirtualAllocEx(process: HANDLE, address: ?*anyopaque, size: usize, allocation: DWORD, protection: DWORD) callconv(.winapi) ?*anyopaque;
pub extern "kernel32" fn VirtualFreeEx(process: HANDLE, address: *anyopaque, size: usize, free_type: DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn WaitNamedPipeW(name: [*:0]const u16, timeout: DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn WriteProcessMemory(process: HANDLE, address: *anyopaque, buffer: *const anyopaque, size: usize, written: ?*usize) callconv(.winapi) BOOL;

pub extern "user32" fn AdjustWindowRectEx(rect: *RECT, style: DWORD, menu: BOOL, extended_style: DWORD) callconv(.winapi) BOOL;
pub extern "user32" fn AdjustWindowRectExForDpi(rect: *RECT, style: DWORD, menu: BOOL, extended_style: DWORD, dpi: UINT) callconv(.winapi) BOOL;
pub extern "user32" fn CallWindowProcW(procedure: WNDPROC, window: HWND, message: UINT, wparam: usize, lparam: isize) callconv(.winapi) isize;
pub extern "user32" fn CreateWindowExA(extended_style: DWORD, class_name: ?[*:0]const u8, title: ?[*:0]const u8, style: DWORD, x: c_int, y: c_int, width: c_int, height: c_int, parent: ?HWND, menu: ?*anyopaque, instance: ?HINSTANCE, parameter: ?*anyopaque) callconv(.winapi) ?HWND;
pub extern "user32" fn CreateWindowExW(extended_style: DWORD, class_name: ?[*:0]const u16, title: ?[*:0]const u16, style: DWORD, x: c_int, y: c_int, width: c_int, height: c_int, parent: ?HWND, menu: ?*anyopaque, instance: ?HINSTANCE, parameter: ?*anyopaque) callconv(.winapi) ?HWND;
pub extern "user32" fn GetAsyncKeyState(key: c_int) callconv(.winapi) i16;
pub extern "user32" fn GetCursorPos(point: *POINT) callconv(.winapi) BOOL;
pub extern "user32" fn GetDesktopWindow() callconv(.winapi) HWND;
pub extern "user32" fn GetDpiForWindow(window: HWND) callconv(.winapi) UINT;
pub extern "user32" fn GetForegroundWindow() callconv(.winapi) ?HWND;
pub extern "user32" fn GetMonitorInfoW(monitor: HMONITOR, information: *MONITORINFO) callconv(.winapi) BOOL;
pub extern "user32" fn GetWindowLongW(window: HWND, index: c_int) callconv(.winapi) i32;
pub extern "user32" fn InvalidateRect(window: ?HWND, rect: ?*const RECT, erase: BOOL) callconv(.winapi) BOOL;
pub extern "user32" fn IsIconic(window: HWND) callconv(.winapi) BOOL;
pub extern "user32" fn MonitorFromWindow(window: HWND, flags: DWORD) callconv(.winapi) ?HMONITOR;
pub extern "user32" fn MoveWindow(window: HWND, x: c_int, y: c_int, width: c_int, height: c_int, repaint: BOOL) callconv(.winapi) BOOL;
pub extern "user32" fn ScreenToClient(window: HWND, point: *POINT) callconv(.winapi) BOOL;
pub extern "user32" fn SetCursor(cursor: ?HCURSOR) callconv(.winapi) ?HCURSOR;
/// name is a resource name, or a number such as IDC_ARROW for one of Windows' own cursors.
pub extern "user32" fn LoadCursorW(instance: ?HINSTANCE, name: usize) callconv(.winapi) ?HCURSOR;
pub extern "user32" fn SetWindowLongW(window: HWND, index: c_int, value: i32) callconv(.winapi) i32;
pub extern "user32" fn SetWindowPos(window: HWND, after: ?HWND, x: c_int, y: c_int, width: c_int, height: c_int, flags: UINT) callconv(.winapi) BOOL;
pub extern "user32" fn ClientToScreen(window: HWND, point: *POINT) callconv(.winapi) BOOL;
pub extern "user32" fn EnumThreadWindows(thread_id: DWORD, callback: WindowEnumProc, parameter: isize) callconv(.winapi) BOOL;
pub extern "user32" fn FindWindowExW(parent: ?HWND, after: ?HWND, class_name: ?[*:0]const u16, title: ?[*:0]const u16) callconv(.winapi) ?HWND;
pub extern "user32" fn GetAncestor(window: HWND, flags: UINT) callconv(.winapi) ?HWND;
pub extern "user32" fn GetClassNameW(window: HWND, name: [*]u16, size: c_int) callconv(.winapi) c_int;
pub extern "user32" fn WindowFromPoint(point: POINT) callconv(.winapi) ?HWND;
pub extern "user32" fn WindowFromDC(dc: HDC) callconv(.winapi) ?HWND;
pub extern "user32" fn ValidateRect(window: ?HWND, rect: ?*const RECT) callconv(.winapi) BOOL;
pub extern "user32" fn GetClientRect(window: HWND, rect: *RECT) callconv(.winapi) BOOL;
pub extern "user32" fn GetDC(window: ?HWND) callconv(.winapi) ?HDC;
pub extern "user32" fn GetWindowRect(window: HWND, rect: *RECT) callconv(.winapi) BOOL;
pub extern "user32" fn GetWindowThreadProcessId(window: HWND, process_id: ?*DWORD) callconv(.winapi) DWORD;
pub extern "user32" fn IsWindowVisible(window: HWND) callconv(.winapi) BOOL;
pub extern "user32" fn PrintWindow(window: HWND, dc: HDC, flags: UINT) callconv(.winapi) BOOL;
pub extern "user32" fn ReleaseDC(window: ?HWND, dc: HDC) callconv(.winapi) c_int;
pub extern "user32" fn SetProcessDpiAwarenessContext(context: isize) callconv(.winapi) BOOL;

pub extern "gdi32" fn BitBlt(dc: HDC, x: c_int, y: c_int, width: c_int, height: c_int, source: HDC, source_x: c_int, source_y: c_int, operation: DWORD) callconv(.winapi) BOOL;
pub extern "gdi32" fn CreateCompatibleBitmap(dc: HDC, width: c_int, height: c_int) callconv(.winapi) ?HBITMAP;
pub extern "gdi32" fn CreateCompatibleDC(dc: ?HDC) callconv(.winapi) ?HDC;
pub extern "gdi32" fn CreateDIBSection(dc: ?HDC, info: *const BITMAPINFO, usage: UINT, bits: *?*anyopaque, section: ?HANDLE, offset: DWORD) callconv(.winapi) ?HBITMAP;
pub extern "gdi32" fn DeleteDC(dc: HDC) callconv(.winapi) BOOL;
pub extern "gdi32" fn DeleteObject(object: HGDIOBJ) callconv(.winapi) BOOL;
pub extern "gdi32" fn SelectObject(dc: HDC, object: HGDIOBJ) callconv(.winapi) ?HGDIOBJ;
pub extern "gdi32" fn SetBrushOrgEx(dc: HDC, x: c_int, y: c_int, previous: ?*POINT) callconv(.winapi) BOOL;
pub extern "gdi32" fn SetStretchBltMode(dc: HDC, mode: c_int) callconv(.winapi) c_int;
pub extern "gdi32" fn StretchBlt(dc: HDC, x: c_int, y: c_int, width: c_int, height: c_int, source: HDC, source_x: c_int, source_y: c_int, source_width: c_int, source_height: c_int, operation: DWORD) callconv(.winapi) BOOL;

pub extern "ole32" fn CreateStreamOnHGlobal(memory: ?HGLOBAL, delete_on_release: BOOL, stream: *?*IStream) callconv(.winapi) HRESULT;
pub extern "ole32" fn GetHGlobalFromStream(stream: *IStream, memory: *HGLOBAL) callconv(.winapi) HRESULT;
pub extern "kernel32" fn CancelIoEx(file: HANDLE, overlapped: ?*OVERLAPPED) callconv(.winapi) BOOL;
pub extern "kernel32" fn ConnectNamedPipe(pipe: HANDLE, overlapped: ?*anyopaque) callconv(.winapi) BOOL;
pub extern "kernel32" fn CreateEventW(attributes: ?*anyopaque, manual_reset: BOOL, initial_state: BOOL, name: ?[*:0]const u16) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn CreateMutexW(attributes: ?*anyopaque, initial_owner: BOOL, name: ?[*:0]const u16) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn CreateNamedPipeW(name: [*:0]const u16, open_mode: DWORD, pipe_mode: DWORD, max_instances: DWORD, out_buffer_size: DWORD, in_buffer_size: DWORD, default_timeout: DWORD, attributes: ?*anyopaque) callconv(.winapi) HANDLE;
pub extern "kernel32" fn CreateThread(attributes: ?*anyopaque, stack_size: usize, start: ThreadProc, parameter: ?*anyopaque, flags: DWORD, thread_id: ?*DWORD) callconv(.winapi) ?HANDLE;
pub extern "kernel32" fn DisableThreadLibraryCalls(module: HMODULE) callconv(.winapi) BOOL;
pub extern "kernel32" fn DisconnectNamedPipe(pipe: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn EnterCriticalSection(section: *CRITICAL_SECTION) callconv(.winapi) void;
pub extern "kernel32" fn FlushFileBuffers(file: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn FlushInstructionCache(process: HANDLE, address: ?*const anyopaque, size: usize) callconv(.winapi) BOOL;
pub extern "kernel32" fn FreeLibrary(module: HMODULE) callconv(.winapi) BOOL;
pub extern "kernel32" fn FreeLibraryAndExitThread(module: HMODULE, exit_code: DWORD) callconv(.winapi) noreturn;
pub extern "kernel32" fn GetCurrentProcess() callconv(.winapi) HANDLE;
pub extern "kernel32" fn GetCurrentProcessId() callconv(.winapi) DWORD;
pub extern "kernel32" fn GetLastError() callconv(.winapi) DWORD;
pub extern "kernel32" fn GetModuleHandleExW(flags: DWORD, name: ?*const anyopaque, module: *?HMODULE) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetModuleHandleW(name: ?[*:0]const u16) callconv(.winapi) ?HMODULE;
pub extern "kernel32" fn GetOverlappedResult(file: HANDLE, overlapped: *OVERLAPPED, count: *DWORD, wait: BOOL) callconv(.winapi) BOOL;
pub extern "kernel32" fn GetProcAddress(module: HMODULE, name: [*:0]const u8) callconv(.winapi) ?FARPROC;
pub extern "kernel32" fn GetSystemDirectoryW(buffer: [*]u16, size: UINT) callconv(.winapi) UINT;
pub extern "kernel32" fn GetTickCount() callconv(.winapi) DWORD;
pub extern "kernel32" fn InitializeCriticalSection(section: *CRITICAL_SECTION) callconv(.winapi) void;
pub extern "kernel32" fn LeaveCriticalSection(section: *CRITICAL_SECTION) callconv(.winapi) void;
pub extern "kernel32" fn LoadLibraryW(name: [*:0]const u16) callconv(.winapi) ?HMODULE;
pub extern "kernel32" fn PeekNamedPipe(pipe: HANDLE, buffer: ?[*]u8, size: DWORD, read: ?*DWORD, available: ?*DWORD, left: ?*DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn ReadFile(file: HANDLE, buffer: [*]u8, size: DWORD, read: ?*DWORD, overlapped: ?*anyopaque) callconv(.winapi) BOOL;
pub extern "kernel32" fn ReleaseMutex(mutex: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn ResetEvent(event: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn SetEvent(event: HANDLE) callconv(.winapi) BOOL;
pub extern "kernel32" fn VirtualProtect(address: *anyopaque, size: usize, protection: DWORD, old_protection: *DWORD) callconv(.winapi) BOOL;
pub extern "kernel32" fn WaitForMultipleObjects(count: DWORD, handles: [*]const HANDLE, all: BOOL, milliseconds: DWORD) callconv(.winapi) DWORD;
pub extern "kernel32" fn WaitForSingleObject(handle: HANDLE, milliseconds: DWORD) callconv(.winapi) DWORD;
pub extern "kernel32" fn WriteFile(file: HANDLE, buffer: [*]const u8, size: DWORD, written: ?*DWORD, overlapped: ?*anyopaque) callconv(.winapi) BOOL;
