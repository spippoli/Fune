/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The official plugins built into the FM-1's firmware (extern/fune-plugins): each compiled on its own with its kreisel_plugin
 * renamed kplug_<name> (build.sh), registered here before the installed ones, so an installed copy of one is left out.
 * MACRO does not fit the app's slot (about 77 KB); MINI is GPL-3.0 and would make the whole firmware GPL. */
#include "kreisel_plugin.h"

const KPlugin *kplug_epiano(void);
const KPlugin *kplug_acid(void);
const KPlugin *kplug_ensemble(void);
const KPlugin *kplug_vector(void);

void fm1_official_plugins(void)
{
    k_plugin_register(kplug_epiano());
    k_plugin_register(kplug_acid());
    k_plugin_register(kplug_ensemble());
    k_plugin_register(kplug_vector());
}
