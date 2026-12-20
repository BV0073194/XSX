/* Stable entry wrapper. post_exploit() lives in vendor/collateral-damage.
   Do not change this signature. See docs/platform/seriesx-systemos-bootstrap.md s5. */
#include <stdint.h>
#include <stddef.h>

void post_exploit(void);

__declspec(dllexport) int payload_entry(void *ctx, size_t ctx_len)
{
    (void)ctx; (void)ctx_len;
    post_exploit();
    return 0;
}