# Local materials and future research ISO

This folder is reserved for future use. Its name conveys no Microsoft approval. The workstation does not discover, import, install or execute files placed here.

| Local folder | Intended contents |
| --- | --- |
| `materials/` | Documents or test data that Microsoft explicitly permits you to store here. |
| `providers/` | An authorized provider distribution, if Microsoft permits local storage and supplies integration instructions. |

Keep credentials, keys and tokens out of both folders. Git ignores the contents, but anyone with access to this directory may still be able to read them. Leave the folders empty until you know which materials and uses are authorized. On a fresh checkout, create the two empty folders locally if needed.

## Research ISO plan

1. Choose a target machine and confirm its firmware, processor, storage, display and input support. The current workstation depends on host virtualization facilities. A standalone boot image would need its own supported boot path and drivers.
2. Build a separate image from project-owned or redistributable research components. Exclude this directory, recovery packages, provider binaries and credentials. Record the image contents and verify the build.
3. Test firmware startup, kernel entry, display, input and orderly shutdown in a disposable VM before considering compatible physical hardware.

A successful research boot establishes only that the included research software runs. Access to protected Xbox components, permission to run SystemOS and Home, and permission to redistribute any software are separate decisions. Assess any future Xbox integration against Microsoft's written terms, supported hardware and documented interfaces. A read-only provider cannot authorize execution.
