param(
    [string]$CertSubject = "CN=ScamMixer Dev Test Driver",
    [string]$OutCerPath = "$PSScriptRoot\ScamMixerDevTest.cer"
)

$ErrorActionPreference = "Stop"

$cert = New-SelfSignedCertificate `
    -Type CodeSigningCert `
    -Subject $CertSubject `
    -KeyExportPolicy Exportable `
    -CertStoreLocation "Cert:\LocalMachine\My"

Export-Certificate -Cert $cert -FilePath $OutCerPath | Out-Null
Import-Certificate -FilePath $OutCerPath -CertStoreLocation "Cert:\LocalMachine\Root" | Out-Null
Import-Certificate -FilePath $OutCerPath -CertStoreLocation "Cert:\LocalMachine\TrustedPublisher" | Out-Null

Write-Host "Installed dev test certificate ($($cert.Thumbprint)) to Root & TrustedPublisher."
Write-Host "Note: Loading self-signed kernel drivers on x64 Windows requires Test Signing Mode:"
Write-Host "  bcdedit /set testsigning on"
