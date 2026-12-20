# M28 JSONL v1

Each UTF-8 line is a single transition. Fields are seq (contiguous positive
integer starting at 1), time (UTC ISO 8601), kind, subject, status, reason
(strings), and evidence (object). An empty reason is the empty string.
The M27 seven-field envelope stays fixed. No key bytes are logged.

Real events live in out/m28/<UTC>/events.jsonl. The source is M27 native WHP.
Research subjects stage1..stage3 never describe Xbox execution. Synthetic
controls live only in scratch/m28/synthetic.jsonl and use separate subjects.
A missing event displays a dash. Identical transitions are never repeated.

| Kind | Permitted status | Evidence |
|---|---|---|
| stage.state | MediaVerified, HandoffAuthorized, SignatureInvalid | research stage |
| entry.taken | EntryTaken | rip and eight distinct vps |
| chain.state | Committed | research only |
| platform.state | PUBLISHER_UNTRUSTED, PLATFORM_UNAVAILABLE | reason |
| media.integrity | MediaVerified, IntegrityFailed | pages, bytes, sha256 of stored media |
| media.signature | SignatureUnchecked | warning, no_publisher_key |
| media.cik | CikUnavailable, CikUnwrapped | reason for unavailable |
| media.decrypt | DataDecrypted | verified digest |
| media.mount | FsMounted | root enumeration |
| media.pe | PeFound | path |
| session.end | PlatformUnavailable, Stopped, Failed | reason |
| control.test | Passed, Failed | synthetic only, test name |

CikUnavailable reasons are no_odk, bad_wrap, empty_cik, invalid_length,
missing_file or provider_unavailable. Unsupported real operations never
emit success. SignatureUnchecked is nonfatal. Synthetic controls cannot
populate any real media cell.
