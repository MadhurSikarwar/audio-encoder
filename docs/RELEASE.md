# Making a release

Nothing of Yosegi is signed today. Windows shows "Unknown publisher" for it, and that is true: there is no certificate. This page says how a release is made now, and what changes once there is one.

## Every release

1. The version is set in `CMakeLists.txt`, once, and the commit has a green run of all CI jobs. The job `installer` installs, upgrades, breaks off, signs and removes that very version on a computer that is thrown away.
2. `scripts\package.ps1` builds `YosegiSetup.exe` and `YosegiSetup.exe.sha256`. From the same programs it always makes the same file: the archive has a fixed order and fixed dates.
3. Both files go to the release on GitHub. The checksum is written into the text of the release as well, because a file beside another one can be replaced together with it.
4. `docs/sbom.cdx.json` is part of the source of that version and names every package, model and tool with its checksum.

The programs themselves are not the same to the last bit when two people build them. The compiler is asked for it (`/Brepro`), but the paths of the build folder and the version of the Windows SDK are part of the result.

## Getting a certificate

A certificate says who publishes a program, so only that person or company can get it. Nobody can do it for them.

| Kind | Where the key is | Good to know |
| --- | --- | --- |
| Azure Artifact Signing (formerly Trusted Signing) | In the service | Billed by the month. For companies, and for single people in some countries only. `signtool` uses it through a library (`/dlib`) and not through a thumbprint, so the one line that calls it in `sign.ps1` changes. |
| OV certificate | On a token or in a cloud service of the seller. Since June 2023 a file is no longer allowed. | Windows warns until enough people have started the program. |
| EV certificate | The same | More checks and more money. It no longer gets rid of the warning at once. |
| SignPath Foundation | In the service | Free for open source projects that it accepts. It signs what its own build makes. |

These conditions change, so look at them again before you pay.

## Signing

With the certificate in the store of the user (the software of the token puts it there):

```powershell
$env:YOSEGI_SIGN_THUMBPRINT = 'the forty digits from certmgr'
powershell -ExecutionPolicy Bypass -File scripts\package.ps1
```

`package.ps1` signs in this order, because each step is part of the next:

1. `Yosegi.exe` and `Remove Yosegi.exe`, before they are packed,
2. `YosegiSetup.exe`, after the archive has been put behind it.

`scripts\sign.ps1` uses SHA-256, adds the time from a public server, so that signatures outlive the certificate, and lets `signtool` check the result. Without a thumbprint it signs nothing and says so. It never asks for a password and never reads one.

The installer takes its archive from in front of the signature. CI tests that with a certificate that it makes for the test, that nobody trusts, and that goes away with the computer.

Check a release before it is published:

```powershell
Get-AuthenticodeSignature YosegiSetup.exe | Format-List Status, SignerCertificate, TimeStamperCertificate
```

`Status` has to be `Valid`, on a computer that is not the one that signed.

## Signing in CI

Not set up. When it is, the certificate must not be reachable from an ordinary run:

- a job of its own, for tags only, with an environment on GitHub that somebody has to approve,
- a login without a password (OpenID Connect) for the service that holds the key, and never a certificate as a secret,
- the job signs what the tested job has built, and builds nothing itself.
