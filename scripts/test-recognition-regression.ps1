#requires -Version 7
[CmdletBinding()]
param([string]$RepositoryRoot = (Split-Path -Parent $PSScriptRoot))
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$exe = (Get-Item -LiteralPath (Join-Path $RepositoryRoot 'build/x64/Release/stronghold-capture.exe')).FullName
$script = Join-Path $PSScriptRoot 'recognition-regression.ps1'
$root = (New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('recognition-regression-' + [guid]::NewGuid()))).FullName
try {
    $archive = (New-Item -ItemType Directory -Path (Join-Path $root 'archive')).FullName
    $maa = (New-Item -ItemType Directory -Path (Join-Path $root 'maa')).FullName
    $baseline = Join-Path $root 'baseline'
    $sampleOutput = 'outputs/synthetic/frame.json'
    $output = Join-Path $baseline $sampleOutput
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $output))

    $process = [Diagnostics.Process]::new()
    $stdout = [IO.MemoryStream]::new()
    try {
        $process.StartInfo.FileName = $exe
        $process.StartInfo.UseShellExecute = $false
        $process.StartInfo.RedirectStandardOutput = $true
        $process.StartInfo.RedirectStandardError = $true
        foreach ($argument in @('analyze-archive', '--archive', $archive, '--maa-root', $maa)) {
            $process.StartInfo.ArgumentList.Add($argument)
        }
        [void]$process.Start()
        $stderr = $process.StandardError.ReadToEndAsync()
        $process.StandardOutput.BaseStream.CopyTo($stdout)
        $process.WaitForExit()
        [void]$stderr.GetAwaiter().GetResult()
        $exitCode = $process.ExitCode
        [IO.File]::WriteAllBytes($output, $stdout.ToArray())
    } finally {
        $stdout.Dispose()
        $process.Dispose()
    }

    $originalHash = (Get-FileHash -LiteralPath $output -Algorithm SHA256).Hash
    $sample = @{
        dataset = 'synthetic'
        sample_id = 'synthetic-sample'
        frame_id = 'frame'
        split = 'development'
        archive_directory = $archive
        exit_code = $exitCode
        output = $sampleOutput
        output_sha256 = $originalHash
    }
    $metadata = @{
        schema = 1
        created_utc = [DateTime]::UtcNow.ToString('o')
        executable_sha256 = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
        source_commit = '0' * 40
        maa_root = $maa
        datasets = @(@{ name = 'synthetic'; directory = $root; manifest_sha256 = '0' * 64 })
        samples = @($sample)
    }
    $metadataPath = Join-Path $baseline 'baseline.json'
    foreach ($expected in 0, 1, 2) {
        if ($expected -eq 1) {
            [IO.File]::AppendAllText($output, ' ')
            $sample.output_sha256 = (Get-FileHash -LiteralPath $output -Algorithm SHA256).Hash
        }
        if ($expected -eq 2) { $sample.output_sha256 = $originalHash }
        $metadata | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $metadataPath -Encoding utf8
        $result = & pwsh -NoProfile -File $script -Compare -Baseline $baseline -MaaRoot $maa -Executable $exe 2>&1
        $actual = $LASTEXITCODE
        $resultText = $result -join [Environment]::NewLine
        if ($actual -ne $expected -or ($expected -eq 2 -and $resultText -notmatch 'SHA-256\s+does\s+not\s+match')) {
            throw "Expected comparison exit code $expected, got ${actual}. $resultText"
        }
    }
    Write-Output 'recognition regression: intact, changed, and SHA-256 mismatch exit codes passed'
} finally {
    # Recurse only inside the unique fixture directory created above.
    [IO.Directory]::Delete($root, $true)
}
exit 0
