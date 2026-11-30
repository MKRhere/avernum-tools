# Builds build\ddraw.dll for 32-bit Windows.
$ErrorActionPreference = 'Stop'

$build = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force $build | Out-Null

zig cc -target x86-windows-gnu -shared -O2 -s -Wall -Wextra `
	-o (Join-Path $build 'ddraw.dll') `
	(Join-Path $PSScriptRoot 'src\ddraw.c') `
	(Join-Path $PSScriptRoot 'src\ddraw.def') `
	-luser32 -lgdi32
exit $LASTEXITCODE
