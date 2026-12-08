# Copyright (c) 2026 Logic Magicians Software
#
# lmsb is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free
# Software Foundation, either version 3 of the License, or (at your option)
# any later version.
#
# lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
# WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
# FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
# details.
#
# You should have received a copy of the GNU General Public License along
# with lmsb.  If not, see <https://www.gnu.org/licenses/>.

<#
.SYNOPSIS
    Report the large files of a folder.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Path,

    [ValidateSet('KB',
                 'MB')]
    [string]$Unit = 'MB',
    [int]$Offset = -1
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

class Report {
    [string]$Name
    hidden [int]$Count = -5

    Report() {
        $this.Name = "none"
    }

    Report([string]$name) {
        $this.Name = $name
    }

    [string] ToString() {
        return "$($this.Name): $($this.Count)"
    }

    static [Report] Empty() {
        return [Report]::new()
    }
}

function Get-LargeFile {
    param([string]$Root, [long]$Limit = 1MB)

    Get-ChildItem -Path $Root -Recurse -File |
        Where-Object { $_.Length -gt $Limit } |
        ForEach-Object {
            [pscustomobject]@{
                Name = $_.Name
                Size = [math]::Round($_.Length / 1MB, 2)
            }
        } |
        Sort-Object Size -Descending
}

$settings = @{
    Url   = "http://host/page#top"
    Tag   = a#b
    Range = -10..10
}

$total = $settings.Count +
    $Offset -
    1
$valid = $total -gt 0 -and
    (Test-Path $Path) -and
    $Unit -in @('KB', 'MB')

$files = Get-LargeFile -Root $Path `
    -Limit 10MB `
    -Verbose

$message = "Found $(($files | Where-Object { $_ -like "*.log" }).Count) logs"
$block = @"
Folder "$Path" holds $(
    @($files).Count
) files { (
"@

if ($valid) {
    foreach ($file in $files) {
        switch ($file.Size) {
            { $_ -gt 100 } { Write-Warning "$($file.Name) is huge" }
            default { Write-Output $file.Name }
        }
    }
} elseif ($total -lt 0) {
    throw "bad total: $total"
} else {
    try {
        Get-Item *
        Remove-Item -Path (Join-Path $Path 'tmp') -ErrorAction Stop
    } catch {
        Write-Error $_
    } finally {
        Write-Output $message
    }
}

Get-Process
    | Sort-Object CPU
    | Select-Object -First 5

do {
    $total++
} until ($total -ge 10)
