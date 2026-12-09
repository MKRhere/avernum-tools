//! The headers of the executable that the process runs, its import table, and
//! changes to its code. Everything here is built for 32-bit x86, so the
//! executable is a PE32 image.

const std = @import("std");
const windows = @import("windows.zig");

pub const FileHeader = extern struct {
	machine: u16,
	number_of_sections: u16,
	time_date_stamp: u32,
	pointer_to_symbol_table: u32,
	number_of_symbols: u32,
	size_of_optional_header: u16,
	characteristics: u16,
};

pub const DataDirectory = extern struct {
	virtual_address: u32,
	size: u32,
};

pub const OptionalHeader = extern struct {
	magic: u16,
	major_linker_version: u8,
	minor_linker_version: u8,
	size_of_code: u32,
	size_of_initialized_data: u32,
	size_of_uninitialized_data: u32,
	address_of_entry_point: u32,
	base_of_code: u32,
	base_of_data: u32,
	image_base: u32,
	section_alignment: u32,
	file_alignment: u32,
	major_operating_system_version: u16,
	minor_operating_system_version: u16,
	major_image_version: u16,
	minor_image_version: u16,
	major_subsystem_version: u16,
	minor_subsystem_version: u16,
	win32_version_value: u32,
	size_of_image: u32,
	size_of_headers: u32,
	check_sum: u32,
	subsystem: u16,
	dll_characteristics: u16,
	size_of_stack_reserve: u32,
	size_of_stack_commit: u32,
	size_of_heap_reserve: u32,
	size_of_heap_commit: u32,
	loader_flags: u32,
	number_of_rva_and_sizes: u32,
	data_directory: [16]DataDirectory,
};

pub const NtHeaders = extern struct {
	signature: u32,
	file_header: FileHeader,
	optional_header: OptionalHeader,
};

const ImportDescriptor = extern struct {
	original_first_thunk: u32,
	time_date_stamp: u32,
	forwarder_chain: u32,
	name: u32,
	first_thunk: u32,
};

const import_directory = 1;
const import_by_ordinal: u32 = 0x80000000;

/// Where the executable is loaded.
pub fn base() [*]u8 {
	return @ptrCast(windows.GetModuleHandleA(null).?);
}

pub fn headers() *const NtHeaders {
	const start = base();
	const offset = std.mem.readInt(u32, start[0x3C..][0..4], .little);
	return @ptrCast(@alignCast(start + offset));
}

fn text(rva: u32) [:0]const u8 {
	return std.mem.span(@as([*:0]const u8, @ptrCast(base() + rva)));
}

/// A function the executable imports, by name or by ordinal.
pub const Import = union(enum) {
	name: []const u8,
	ordinal: u16,
};

/// The import address table slot of a function the executable imports, or null.
pub fn importSlot(library: []const u8, function: Import) ?*usize {
	const start = base();
	const directory = headers().optional_header.data_directory[import_directory];
	var descriptor: [*]const ImportDescriptor = @ptrCast(@alignCast(start + directory.virtual_address));

	while (descriptor[0].name != 0) : (descriptor += 1) {
		if (!std.ascii.eqlIgnoreCase(text(descriptor[0].name), library))
			continue;
		const names: [*]const u32 = @ptrCast(@alignCast(start + descriptor[0].original_first_thunk));
		const slots: [*]usize = @ptrCast(@alignCast(start + descriptor[0].first_thunk));
		var i: usize = 0;
		while (names[i] != 0) : (i += 1) {
			const by_ordinal = names[i] & import_by_ordinal != 0;
			const found = switch (function) {
				.ordinal => |ordinal| by_ordinal and names[i] & 0xFFFF == ordinal,
				// The name follows a two-byte hint.
				.name => |name| !by_ordinal and std.mem.eql(u8, text(names[i] + 2), name),
			};
			if (found)
				return &slots[i];
		}
	}
	return null;
}

/// Writes code over the executable's, if its code at the address is what the
/// caller expects, and returns whether it did.
pub fn patchCode(address: usize, expected: []const u8, replacement: []const u8) bool {
	const code: [*]u8 = @ptrFromInt(address);
	var protection: windows.DWORD = undefined;

	if (!std.mem.eql(u8, code[0..expected.len], expected))
		return false;
	if (windows.VirtualProtect(code, replacement.len, windows.PAGE_EXECUTE_READWRITE, &protection) == 0)
		return false;
	@memcpy(code[0..replacement.len], replacement);
	_ = windows.VirtualProtect(code, replacement.len, protection, &protection);
	_ = windows.FlushInstructionCache(windows.GetCurrentProcess(), code, replacement.len);
	return true;
}

/// Replaces an import of the executable and returns what was there, or 0 if the executable doesn't import it.
pub fn replaceImport(library: []const u8, function: Import, replacement: usize) usize {
	const slot = importSlot(library, function) orelse return 0;
	var protection: windows.DWORD = undefined;

	_ = windows.VirtualProtect(slot, @sizeOf(usize), windows.PAGE_READWRITE, &protection);
	const previous = @atomicRmw(usize, slot, .Xchg, replacement, .seq_cst);
	_ = windows.VirtualProtect(slot, @sizeOf(usize), protection, &protection);
	return previous;
}
