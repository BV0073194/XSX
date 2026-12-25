# Ledger

Append only. One row per pinned artifact or console interaction.

| ts | item | value | note |
|---|---|---|---|
| 2026-12-24T03:20Z | collateral-damage SHA | aaedf1cf5fbb4ce441e7790ecd1f5b0104b0a92d | submodule pin, `nightly-6-gaaedf1c` |
| 2026-12-24T03:20Z | solstice SHA | c9ead89f190d976c2594e5976d2b1c727de1621a | submodule pin, `nightly-20-gc9ead89` |
| 2026-12-24T03:20Z | target build | 25398.4478 / 25398.4908 / 25398.4909 | gated kernels; none observed on this host |
| 2026-12-24T03:20Z | host ncat version | not installed | `tools/sx.py run` is the listener (spec s5) |
| 2026-12-24T03:20Z | host python | 3.14.7 | runs `tools/sx.py` and `tools/recover.py` |
| 2026-12-24T03:20Z | host MSBuild | 18.10.1.42706 | builds `out/run.exe` via `tools/build-run.ps1` |
| 2026-12-24T03:20Z | host MSVC toolset | 14.51.36231 | `v143`, Release x64 |
| 2026-12-24T03:20Z | gamescript_autosave.txt | 15098 B sha256 632d948d87c00fd1ed2c0994d15622c09f39553f182467ba09dfef90b1e35a4a | Route A, vendored prebuilt |
| 2026-12-24T03:20Z | gamescript_autosave_network.txt | 14672 B sha256 756a4961b3c11663652e81ae602e8730d6da229121a5785ff5bceba63f62a713 | Route B, vendored prebuilt |
| 2026-12-24T03:20Z | stage2.bin | 5632 B sha256 b32fff34dc5e48a82c2bd2aab551d997ddd9f46967b25dae78c5f16409b4bfee | solstice PE loader, vendored prebuilt |
| 2026-12-24T03:20Z | payload_server_win_x64.exe | 779776 B sha256 50b04401bb4430cdb193ff25dd9a8988eaca5f99a850fa071851bd0fd9d5ebda | legacy 4-byte framing, vendored prebuilt |
| 2026-12-24T03:20Z | run.exe | 163328 B sha256 774d7e64938007d40f7556a83a1c248c6522547f651b207ec912d5966a096bce | Collateral Damage exploit, built from the pinned vendor sources |
| 2026-12-24T08:53:17Z | GameScript PC msixbundle | 1124528 B sha256 3f589961bba8d81de00ba134cce9b66f86efe5e32e5e8bf828e89c286fca737d sha1 375c133d55225e5a1d5b118f1a83b80efd94cc7f | MS Store 9PB1GW72NV4W retail, v1.0.2.0 x64, PFN 27878ConstantineTarasenko.458004FD2C47C_c8b3w9r5va522, vendored at vendor/collateral-damage/gamescript_pc/
| 2026-12-24T08:53:17Z | GameScript.exe (inside bundle) | 2346496 B sha256 7f8321b1d6c0d9e1d11bde59a8315523a88706acb8984a91e8635d965acba11c | native UWP entry, engine statically linked; slBus_*/pointer* API strings confirmed present
| 2026-12-24T08:53:17Z | Microsoft.VCLibs.140.00 x64 appx | 896581 B sha256 9c17b521f9d690a1f504da5108ed6eec5669eb3a8fd1331eef43e40d84e74283 | GameScript dependency 14.0.33519.0
| 2026-12-24T08:53:17Z | win11_eval_22621.iso | 5088602112 B sha256 ebbc79106715f44f5020f77bd90721b17c5a877cbc15a3535b99155493a1bb3f sha1 ebe28c18835d7bc07da0a0d32dd5d817323a0bd6 | Win11 22H2 22621.525 CLIENTENTERPRISEEVAL en-US, archive.org item 22621.525.220925-0207.ni-release-svc-refresh-cliententerpriseeval-oemret-x-64-fre-en-us, sha1 verified; build\m30/
| 2026-12-24T08:58:21Z | GameScript PC vtable check | RVA 0x16faf8, 3 slots, slot1 0x14010d370 | matches carrot_c4k3 PoC offset; gspoc.txt runs unmodified on PC 1.0.2.0 x64; see vendor/collateral-damage/gamescript_pc/README.md
| 2026-12-25T14:18Z | VM GSXLAB guest | Win11 Ent Eval 22621.525, static 172.23.100.50/20 gw 172.23.96.1, Administrator/Passw0rd1!, Hyper-V Gen2, drives C:OS D:UNATTEND E:ISO | SystemOS-guest stand-in for PLAT-SX-001 Tier 1 rehearsal |
| 2026-12-25T14:18Z | wlms forced-shutdown | guest wlms.exe kills VM ~60 min after boot (Event 1074); sc config denied; registry Start=4 ineffective | work in <50 min bursts per boot; reboot via host Start-VM |
| 2026-12-25T14:18Z | Game Script UWP package | 27878ConstantineTarasenko.458004FD2C47C_1.0.2.0_x64__c8b3w9r5va522 installed in guest; activation via explorer shell:AppsFolder\<PFN>!App | AFH window flaky: renders sometimes (GS splash), GameScript.exe module never loads |
| 2026-12-25T14:18Z | shellcode | 48 C7 C0 37 13 00 00 C3 (mov rax,0x1337; ret) | carrot_c4k3 CVE-2024-30088 PoC return-value probe |
| 2026-12-25T14:18Z | injection primitive | CreateRemoteThread(start=VirtualAllocEx shellcode) into session-1 explorer.exe; thread exit code = rax = 0x1337 | ucrtbase longjmp jmpbuf-cookie path dies 0xC0000409 under CreateRemoteThread (rdx uncontrolled); direct thread start bypasses it |
| 2026-12-25T14:18Z | PoC run dr15 | 2026-12-25T05:36-08:00 explorer pid 852 exit 0x00001337 | first guest success; task gsd15 |
| 2026-12-25T14:18Z | PoC runs dr16-dr21 | explorer pids 5100/4088/5584/5584/4188/5584, all exit 0x00001337; dr21 = evidence run | 7 successful 0x1337 executions total; tasks gsd16-gsd21 |
| 2026-12-25T14:18Z | proof.png (dr21) | 450455 B sha256 093C0F5E47819BA9BB32DC7EB7FC14803DF1C673BE233BAC7AE61DAF61210A58 | guest desktop capture, black WinForms window, green text incl. "Shellcode return value: 0x0000000000001337"; build/m30/vm/out/guest/proof21.png, copied to proof.png |
| 2026-12-25T14:18Z | poc_out.txt | 47 B sha256 37DEA7B0723A724F6928F9AD4A417704017F3728E848BD0BA79110F18FA0E3EC | content: Shellcode return value: 0x0000000000001337 |
| 2026-12-25T14:18Z | dr21.log | sha256 437B4B9A3260E0A15B18E94D55A13D03C9792CACE3655AD2FD78D812EC5DF6EA | transcript: target explorer pid 5584 shellcode @ 0x28c0000 thread exit 0x00001337 |
| 2026-12-25T14:18Z | dr15.log | sha256 9B60AD727EA556C14B1BA02C73D16ED7D2305569BAF6DF4E50948B6322FA6A66 | first-success transcript |
| 2026-12-25T14:18Z | guest task harness | schtasks /create /tn gsdN /xml C:\lab\taskN.xml (InteractiveToken, Administrator, PT30M, powershell -File C:\lab\drN.ps1); XML must be BOM-free | session-1 UI work from WinRM session-0 host |
