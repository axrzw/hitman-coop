# This fork's update key, made once by the repo's owner on their own PC (Windows PowerShell):
#   powershell -ExecutionPolicy Bypass -File tools\make-update-key.ps1
# 1. Makes an ECDSA P-256 key (nothing is sent anywhere).
# 2. Copies its private half (base64) to the clipboard and opens the repo's "new secret" page:
#    name it UPDATE_KEY_BLOB and paste. The release workflow signs update.txt with it.
# 3. Writes UpdateKey.h (the public half) next to this script, for plugin/Src/UpdateKey.h.
# Keep update-key.blob (also written next to this script) somewhere safe as a backup.
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Core
$Params = New-Object System.Security.Cryptography.CngKeyCreationParameters
$Params.ExportPolicy = [System.Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
$Key = [System.Security.Cryptography.CngKey]::Create([System.Security.Cryptography.CngAlgorithm]::ECDsaP256, $null, $Params)
$Private = $Key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
$Public = $Key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
[IO.File]::WriteAllBytes((Join-Path $PSScriptRoot "update-key.blob"), $Private)
$Hex = ($Public | ForEach-Object { "0x{0:x2}" -f $_ }) -join ", "
$Header = "#pragma once`n`n// This fork's update key (tools/make-update-key.ps1): the public half, a BCRYPT_ECCPUBLIC_BLOB.`nconstexpr unsigned char c_UpdateKey[$($Public.Length)] = { $Hex };`n"
[IO.File]::WriteAllText((Join-Path $PSScriptRoot "UpdateKey.h"), $Header)
Set-Clipboard -Value ([Convert]::ToBase64String($Private))
Start-Process "https://github.com/axrzw/hitman-coop/settings/secrets/actions/new"
Write-Host "The private key is on the clipboard: on the page that opened, Name = UPDATE_KEY_BLOB, paste it as the Secret, Add secret."
Write-Host "Then send UpdateKey.h (in $PSScriptRoot) in the chat. Keep update-key.blob as a backup."
