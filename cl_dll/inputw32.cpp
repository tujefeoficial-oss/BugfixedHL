name: Build Client DLL

on:
  workflow_dispatch:
  push:
    branches: [ patch-1 ]

jobs:
  build-windows:
    runs-on: windows-latest

    steps:
      - uses: actions/checkout@v4
        with:
          fetch-depth: 0

      - name: Setup MSBuild
        uses: microsoft/setup-msbuild@v2

      # PreBuild.bat derives APP_VERSION_C from "git describe"; without a tag that
      # is not a valid RC version. Pin it by pattern (not by line number) and keep
      # the file's original byte encoding.
      - name: Fix RC version lines
        shell: pwsh
        run: |
          $latin1 = [System.Text.Encoding]::GetEncoding(28591)
          Get-ChildItem -Path . -Include client.rc,hl.rc -Recurse | ForEach-Object {
            $text = [System.IO.File]::ReadAllText($_.FullName, $latin1)
            $text = $text -replace 'FILEVERSION APP_VERSION_C', 'FILEVERSION 1,5,1,0'
            $text = $text -replace 'PRODUCTVERSION APP_VERSION_C', 'PRODUCTVERSION 1,5,1,0'
            [System.IO.File]::WriteAllText($_.FullName, $text, $latin1)
          }

      - name: Build client and hl
        shell: pwsh
        run: |
          $sdk = (Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\Include" -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1).Name
          if (-not $sdk) { $sdk = "10.0.22621.0" }
          $toolset = "v145"
          if (-not (Test-Path "C:\Program Files\Microsoft Visual Studio\18\Enterprise\MSBuild\Microsoft\VC\v145")) {
            $toolset = "v143"
          }

          # A failing msbuild call does not fail a pwsh step by itself (only the
          # last command's exit code counts), so check each target explicitly.
          foreach ($target in @("client", "hl")) {
            msbuild multiplayer.sln -target:$target -p:Configuration=Release -p:Platform=Win32 -p:WindowsTargetPlatformVersion=$sdk -p:PlatformToolset=$toolset -p:PreferredToolArchitecture=x86 -nologo -verbosity:minimal
            if ($LASTEXITCODE -ne 0) {
              Write-Error "msbuild target '$target' failed with exit code $LASTEXITCODE"
              exit $LASTEXITCODE
            }
          }

      - name: Collect binaries
        shell: pwsh
        run: |
          $client = "cl_dll/msvc/Release/client.dll"
          $hl     = "dlls/msvc/Release/hl.dll"

          foreach ($f in @($client, $hl)) {
            if (-not (Test-Path $f)) {
              Write-Host "Missing expected output: $f"
              Get-ChildItem -Path . -Include client.dll,hl.dll -Recurse | ForEach-Object { Write-Host "Found: $($_.FullName)" }
              Write-Error "Build output not found: $f"
              exit 1
            }
          }

          New-Item -ItemType Directory -Force -Path artifact/cl_dlls, artifact/dlls | Out-Null
          Copy-Item $client -Destination artifact/cl_dlls/
          Copy-Item $hl     -Destination artifact/dlls/
          Get-ChildItem -Path artifact -Recurse -File | ForEach-Object { Write-Host $_.FullName }

      - uses: actions/upload-artifact@v4
        with:
          name: bugfixedhl-win32
          path: artifact/
          if-no-files-found: error
