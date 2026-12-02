/* The adapter of the standard fake lens (Tamron F051) to the common "fake lens" interface (sim/lens_sim.h),
 * implemented by sim/lens_sim_std.c. */
#ifndef LENS_SIM_STD_H
#define LENS_SIM_STD_H

#include "lens_sim.h"
#include "lens_std.h"

/* The standard fake `l`, initialised by the caller (lstd_init), seen through the common interface. */
lens_sim_t lens_sim_std(lstd_t *l);

#endif
