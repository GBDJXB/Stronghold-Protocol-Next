[CmdletBinding()]
param([switch]$StaticOnly)
$ErrorActionPreference = 'Stop'
$arguments = @('-B', '-X', 'utf8', (Join-Path $PSScriptRoot 'check_knowledge.py'))
if ($StaticOnly) { $arguments += '--static-only' }
& python @arguments
if ($LASTEXITCODE -ne 0) { throw "Knowledge checks failed with exit code $LASTEXITCODE" }
