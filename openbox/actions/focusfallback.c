#include "openbox/actions.h"
#include "openbox/focus.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_focusfallback_startup(void)
{
    actions_register("FocusFallback", nullptr, nullptr, run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    if (data->client && data->client == focus_client)
        focus_fallback(false, false, true, false);
    return false;
}
