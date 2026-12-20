"""Read-only SystemOS user-data inspection. The provider owns the access decision."""
from dataclasses import asdict, dataclass
from typing import BinaryIO, ContextManager, Protocol

if __package__:
    from . import boot_inventory, vbi
else:
    import boot_inventory
    import vbi


@dataclass(frozen=True)
class SystemPackage:
    """Exact identity of the recovery package requested for inspection."""
    sha256: str
    file_bytes: int
    user_data_bytes: int


class SystemUserDataProvider(Protocol):
    def open_system_user_data(self, package: SystemPackage) -> ContextManager[BinaryIO]:
        """Independently authenticate the package and authorize this read, or deny it.

        The stream must contain only the complete user-data region. No key material
        or execution authority is exchanged. The caller's metadata grants no rights.
        """
        ...


def inspect(archive, events, *, provider: SystemUserDataProvider | None = None):
    """Check the current recovery inventory before requesting any user data."""
    ends = [e for e in events if e["kind"] == "session.end"]
    integrity = [e for e in events if e["kind"] == "media.integrity"]
    if (len(ends) != 1 or ends[0] is not events[-1] or ends[0]["subject"] != "xbox"
            or ends[0]["status"] != "PlatformUnavailable" or ends[0]["evidence"].get("verified") != 46
            or len(integrity) != 46 or len({e["subject"].casefold() for e in integrity}) != 46
            or any(e["status"] != "MediaVerified" for e in integrity)):
        raise ValueError("Expected a complete native recovery inventory with 46 verified files")

    system = boot_inventory.inspect(archive, events, complete=True)["system.xvd"]
    if not system["user_data_bytes"] or not system["user_data_hash"]:
        raise ValueError("Missing system.xvd user-data length or hash")
    package = SystemPackage(system["sha256"], system["file_bytes"], system["user_data_bytes"])
    result = {"package": "system.xvd", **asdict(package), "matched_packages": len(integrity),
              "execution_authorized": False}
    if provider is None:
        return dict(result, status="ProviderUnavailable",
                    reason="No authorized SystemOS user-data provider is configured.")

    # Only trusted application code can supply an adapter. Never select one from
    # an archive, event log, executable search path or command-line argument.
    try:
        report = None
        with provider.open_system_user_data(package) as stream:
            report = vbi.inspect_stream(stream, package.user_data_bytes)
        if report is None:  # A provider context manager suppressed a stream error.
            raise ValueError("Missing provider result")
    except PermissionError:
        return dict(result, status="AccessDenied", reason="The provider denied the SystemOS read.")
    except Exception:
        # A provider error could contain private diagnostics. Do not echo them.
        return dict(result, status="ReadFailed", reason="Provider read or VBI structure check failed.")
    try:
        comparison = boot_inventory.compare_fields(system, report)
    except ValueError as exc:
        return dict(result, status="SourceMismatch", reason=str(exc))
    return dict(result, status="StructureInspected", reason=comparison, vbi=report)
