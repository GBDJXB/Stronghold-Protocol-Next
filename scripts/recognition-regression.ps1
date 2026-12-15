#requires -Version 7
[CmdletBinding(DefaultParameterSetName = 'Record')]
param(
    [Parameter(ParameterSetName = 'Record')][switch]$Record,
    [Parameter(ParameterSetName = 'Compare')][switch]$Compare,
    [Parameter(ParameterSetName = 'Record')][string[]]$DatasetDirectory,
    [Parameter(ParameterSetName = 'Compare')][string]$Report,
    [string]$Baseline,
    [string]$MaaRoot,
    [string]$Executable = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build\x64\Release\stronghold-capture.exe'),
    [int]$ThrottleLimit = 4
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-Directory([string]$Path) {
    $item = Get-Item -LiteralPath $Path -Force
    if ($item -isnot [IO.DirectoryInfo]) { throw "Expected a filesystem directory: $Path" }
    $item.FullName
}

function Assert-PathSegment([string]$Name) {
    if ([string]::IsNullOrWhiteSpace($Name) -or $Name -match '[<>:"/\\|?*\x00-\x1f]|[. ]$') {
        throw "Invalid output path component: '$Name'"
    }
}

function Get-ChangedKeys([byte[]]$OldBytes, [byte[]]$NewBytes) {
    $oldDocument = $null
    $newDocument = $null
    try {
        $options = [Text.Json.JsonDocumentOptions]::new()
        $oldDocument = [Text.Json.JsonDocument]::Parse([ReadOnlyMemory[byte]]::new($OldBytes), $options)
        $newDocument = [Text.Json.JsonDocument]::Parse([ReadOnlyMemory[byte]]::new($NewBytes), $options)
        $old = $oldDocument.RootElement
        $new = $newDocument.RootElement
        $keys = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
        foreach ($root in @($old, $new)) {
            if ($root.ValueKind -eq 'Object') {
                foreach ($property in $root.EnumerateObject()) { [void]$keys.Add($property.Name) }
            }
        }
        foreach ($key in $keys) {
            $oldValue = [Text.Json.JsonElement]::new()
            $newValue = [Text.Json.JsonElement]::new()
            if ($old.ValueKind -ne 'Object' -or $new.ValueKind -ne 'Object' -or
                -not $old.TryGetProperty($key, [ref]$oldValue) -or
                -not $new.TryGetProperty($key, [ref]$newValue) -or
                -not [string]::Equals($oldValue.GetRawText(), $newValue.GetRawText(), [StringComparison]::Ordinal)) { $key }
        }
    } catch [Text.Json.JsonException] {
        'unparseable'
    } finally {
        if ($null -ne $oldDocument) { $oldDocument.Dispose() }
        if ($null -ne $newDocument) { $newDocument.Dispose() }
    }
}

$workingDirectory = $null
$status = 2
try {
    if ((-not $Record -and -not $Compare) -or [string]::IsNullOrWhiteSpace($Baseline) -or
        [string]::IsNullOrWhiteSpace($MaaRoot) -or ($Record -and -not $DatasetDirectory) -or
        $ThrottleLimit -lt 1) {
        throw 'Specify -Record with -DatasetDirectory, or -Compare, plus -Baseline, -MaaRoot and a positive -ThrottleLimit.'
    }
    $baselinePath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Baseline)
    if ($Record -and (Test-Path -LiteralPath $baselinePath)) { throw "Baseline already exists: $baselinePath" }
    $MaaRoot = Resolve-Directory $MaaRoot
    $exe = Get-Item -LiteralPath $Executable -Force
    if ($exe -isnot [IO.FileInfo]) { throw "Expected an executable file: $Executable" }
    $Executable = $exe.FullName
    $executableHash = (Get-FileHash -LiteralPath $Executable -Algorithm SHA256).Hash
    $datasets = @{}
    $reportPath = $null

    if ($Record) {
        $commit = git -C (Split-Path -Parent $PSScriptRoot) rev-parse HEAD
        if ($LASTEXITCODE -ne 0) { throw 'Cannot determine source commit.' }
        $samples = @(
            foreach ($directory in $DatasetDirectory) {
                $directory = Resolve-Directory $directory
                $name = Split-Path -Leaf $directory
                Assert-PathSegment $name
                if ($datasets.ContainsKey($name)) { throw "Duplicate dataset name: $name" }
                $manifestPath = Join-Path $directory 'manifest.json'
                $manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
                if ($manifest.samples -isnot [array]) { throw "Expected a samples array: $manifestPath" }
                $datasets[$name] = [ordered]@{
                    name = $name
                    directory = $directory
                    manifest_sha256 = (Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash
                }
                foreach ($sample in $manifest.samples) {
                    [ordered]@{
                        dataset = $name
                        sample_id = $sample.sample_id
                        frame_id = $sample.frame_id
                        split = $sample.split
                        archive_directory = $sample.archive_directory
                        exit_code = 0
                        output = "outputs/$name/$($sample.frame_id).json"
                        output_sha256 = $null
                    }
                }
            }
        )
    } else {
        $baselinePath = Resolve-Directory $baselinePath
        if ($PSBoundParameters.ContainsKey('Report')) {
            $reportPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
            if (Test-Path -LiteralPath $reportPath) { throw "Report already exists: $reportPath" }
            [void](Resolve-Directory (Split-Path -Parent $reportPath))
        }
        $metadata = Get-Content -LiteralPath (Join-Path $baselinePath 'baseline.json') -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
        if ($metadata.schema -cne 1 -or $metadata.datasets -isnot [array] -or $metadata.samples -isnot [array] -or
            $metadata.executable_sha256 -notmatch '^[0-9a-f]{64}$' -or
            $metadata.source_commit -notmatch '^(?:[0-9a-f]{40}|[0-9a-f]{64})$' -or
            [string]::IsNullOrWhiteSpace($metadata.created_utc) -or [string]::IsNullOrWhiteSpace($metadata.maa_root)) {
            throw 'Invalid baseline metadata.'
        }
        foreach ($dataset in $metadata.datasets) {
            Assert-PathSegment $dataset.name
            if ($datasets.ContainsKey($dataset.name) -or $dataset.manifest_sha256 -notmatch '^[0-9a-f]{64}$' -or
                [string]::IsNullOrWhiteSpace($dataset.directory)) { throw "Invalid baseline dataset: $($dataset.name)" }
            $datasets[$dataset.name] = $dataset
        }
        $samples = $metadata.samples
        if ($executableHash -eq $metadata.executable_sha256) { Write-Warning 'Executable SHA-256 matches the baseline executable.' }
        if ($MaaRoot -ne $metadata.maa_root) { Write-Warning "MAA root differs from the baseline: $($metadata.maa_root)" }
    }

    $samples = @($samples | Sort-Object { $_.dataset }, { $_.sample_id })
    $outputs = @{}
    foreach ($sample in $samples) {
        Assert-PathSegment $sample.dataset
        Assert-PathSegment $sample.frame_id
        $output = "outputs/$($sample.dataset)/$($sample.frame_id).json"
        if (-not $datasets.ContainsKey($sample.dataset) -or $sample.output -cne $output -or
            [string]::IsNullOrWhiteSpace($sample.sample_id) -or [string]::IsNullOrWhiteSpace($sample.split) -or
            [string]::IsNullOrWhiteSpace($sample.archive_directory) -or
            -not [IO.Path]::IsPathFullyQualified($sample.archive_directory)) { throw "Invalid sample: $output" }
        if ($outputs.ContainsKey($output)) { throw "Duplicate frame_id: $output" }
        $outputs[$output] = $true
        [void](Resolve-Directory $sample.archive_directory)
        if ($Compare -and ($sample.exit_code -isnot [int] -and $sample.exit_code -isnot [long] -or
            $sample.output_sha256 -notmatch '^[0-9a-f]{64}$' -or
            -not (Test-Path -LiteralPath (Join-Path $baselinePath $output) -PathType Leaf))) {
            throw "Invalid baseline output: $output"
        }
        if ($Compare) {
            $outputHash = (Get-FileHash -LiteralPath (Join-Path $baselinePath $output) -Algorithm SHA256).Hash
            if ($outputHash -ne $sample.output_sha256) {
                throw "Output $output SHA-256 does not match the baseline record."
            }
        }
    }

    $outputRoot = $baselinePath
    if ($Record) {
        $parent = Split-Path -Parent $baselinePath
        [void](Resolve-Directory $parent)
        $workingDirectory = Join-Path $parent ('.recognition-regression-' + [guid]::NewGuid().ToString('N'))
        [void][IO.Directory]::CreateDirectory($workingDirectory)
        $outputRoot = $workingDirectory
        foreach ($name in $datasets.Keys) { [void][IO.Directory]::CreateDirectory((Join-Path $outputRoot "outputs/$name")) }
    }

    $total = $samples.Count
    $completed = 0
    $isRecord = [bool]$Record
    $activity = 'Analyzing archives'
    Write-Progress -Activity $activity -Status "0 of $total"
    $results = @(
        $samples | ForEach-Object -Parallel {
            $ErrorActionPreference = 'Stop'
            $sample = $_
            $path = Join-Path $using:outputRoot $sample.output
            $process = [Diagnostics.Process]::new()
            $stdout = [IO.MemoryStream]::new()
            try {
                $process.StartInfo.FileName = $using:Executable
                $process.StartInfo.UseShellExecute = $false
                $process.StartInfo.RedirectStandardOutput = $true
                $process.StartInfo.RedirectStandardError = $true
                foreach ($argument in @('analyze-archive', '--archive', $sample.archive_directory, '--maa-root', $using:MaaRoot)) {
                    $process.StartInfo.ArgumentList.Add($argument)
                }
                [void]$process.Start()
                $stderr = $process.StandardError.ReadToEndAsync()
                # Capture stdout before any decoding or line splitting.
                $process.StandardOutput.BaseStream.CopyTo($stdout)
                $process.WaitForExit()
                $errorText = $stderr.GetAwaiter().GetResult()
                $exitCode = $process.ExitCode
                $bytes = $stdout.ToArray()
                if ($using:isRecord) {
                    if ($exitCode -ne 0) { throw "analyze-archive exited $exitCode. $errorText" }
                    [IO.File]::WriteAllBytes($path, $bytes)
                    $sample.output_sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
                } else {
                    $oldBytes = [IO.File]::ReadAllBytes($path)
                    if ($sample.exit_code -ne $exitCode -or
                        -not [Collections.StructuralComparisons]::StructuralEqualityComparer.Equals($oldBytes, $bytes)) {
                        [pscustomobject]@{
                            dataset = $sample.dataset
                            sample_id = $sample.sample_id
                            frame_id = $sample.frame_id
                            old_exit_code = $sample.exit_code
                            new_exit_code = $exitCode
                            old_bytes = $oldBytes
                            new_bytes = $bytes
                        }
                    }
                }
            } catch {
                throw "$($sample.dataset)/$($sample.sample_id) $($sample.frame_id): $($_.Exception.Message)"
            } finally {
                $stdout.Dispose()
                $process.Dispose()
            }
            # One completion marker per successful worker, including matching samples.
            $true
        } -ThrottleLimit $ThrottleLimit | ForEach-Object {
            if ($_ -is [bool]) {
                $completed++
                Write-Progress -Activity $activity -Status "$completed of $total" -PercentComplete (100 * $completed / $total)
            } else { $_ }
        }
    )
    if ($completed -ne $total) { throw "Analysis failed for $($total - $completed) sample(s)." }

    if ($Record) {
        [ordered]@{
            schema = 1
            created_utc = [DateTime]::UtcNow.ToString('o')
            executable_sha256 = $executableHash
            source_commit = $commit
            maa_root = $MaaRoot
            datasets = @($datasets.Values | Sort-Object { $_.name })
            samples = $samples
        } | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $workingDirectory 'baseline.json') -Encoding utf8
        [IO.Directory]::Move($workingDirectory, $baselinePath)
        $workingDirectory = $null
        Write-Output "Recorded $total samples."
    } else {
        $changed = @(
            foreach ($row in ($results | Sort-Object dataset, sample_id, frame_id)) {
                [pscustomobject]@{
                    dataset = $row.dataset
                    sample_id = $row.sample_id
                    frame_id = $row.frame_id
                    old_exit_code = $row.old_exit_code
                    new_exit_code = $row.new_exit_code
                    old_output = [Text.Encoding]::UTF8.GetString($row.old_bytes)
                    new_output = [Text.Encoding]::UTF8.GetString($row.new_bytes)
                    keys = @(Get-ChangedKeys $row.old_bytes $row.new_bytes)
                }
            }
        )
        $summary = [ordered]@{ total = $total; matched = $total - $changed.Count; changed = $changed.Count }
        if ($null -ne $reportPath) {
            $json = [ordered]@{ summary = $summary; changed_samples = $changed } | ConvertTo-Json -Depth 8
            $stream = [IO.File]::Open($reportPath, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
            try {
                $bytes = [Text.Encoding]::UTF8.GetBytes($json)
                $stream.Write($bytes, 0, $bytes.Length)
            } finally { $stream.Dispose() }
        }
        Write-Output "total: $total, matched: $($summary.matched), changed: $($summary.changed)"
        foreach ($row in $changed) {
            $keys = if ($row.keys.Count) { $row.keys -join ', ' } else { '(bytes or exit code only)' }
            Write-Output "$($row.dataset)/$($row.sample_id) $($row.frame_id): $keys"
        }
        if ($changed.Count) { $status = 1 }
    }
    if ($status -eq 2) { $status = 0 }
} catch {
    Write-Error -Message $_.Exception.Message -ErrorAction Continue
} finally {
    Write-Progress -Activity 'Analyzing archives' -Completed
    if ($null -ne $workingDirectory -and [IO.Directory]::Exists($workingDirectory)) {
        $resolved = [IO.Path]::GetFullPath($workingDirectory)
        if ([IO.Path]::GetDirectoryName($resolved) -eq [IO.Path]::GetDirectoryName($baselinePath)) {
            [IO.Directory]::Delete($resolved, $true)
        }
    }
}
exit $status
