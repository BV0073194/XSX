/* Stable entry wrapper. post_exploit() lives in vendor/collateral-damage.
   Do not change this signature. See docs/platform/seriesx-systemos-bootstrap.md s5. */
#include <stdint.h>
#include <stddef.h>
#include <winsock2.h>

void post_exploit(SOCKET sock);

__declspec(dllexport) int payload_entry(void *ctx, size_t ctx_len)
{
    (void)ctx_len;
    post_exploit((SOCKET)(uintptr_t)ctx);
    return 0;
}
