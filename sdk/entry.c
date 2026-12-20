#include "qg_sdk.h"

// The host passes one live ABI table, not a command-line string.
int app_main(int argc, char **argv)
{
    if (argc != 1 || !argv || !argv[0]) return -1;
    const qg_sdk_t *api = (const qg_sdk_t *)argv[0];
    if (api->abi != QG_ABI || !api->state) return -1;
    qg_app(api);
    return 0;
}
