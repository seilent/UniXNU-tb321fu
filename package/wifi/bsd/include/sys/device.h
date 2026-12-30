// SPDX-License-Identifier: MIT
#pragma once
#include <shim/kern.h>

enum devclass { DV_DULL, DV_IFNET };

enum { DVACT_QUIESCE = 1, DVACT_SUSPEND, DVACT_RESUME, DVACT_WAKEUP, DVACT_POWERDOWN };

struct device {
	enum devclass dv_class;
	int dv_unit;
	char dv_xname[16];
};

struct cfattach {
	size_t ca_devsize;
	int (*ca_match)(struct device *, void *, void *);
	void (*ca_attach)(struct device *, struct device *, void *);
	int (*ca_detach)(struct device *, int);
	int (*ca_activate)(struct device *, int);
};

struct cfdriver {
	void **cd_devs;
	const char *cd_name;
	enum devclass cd_class;
};

void config_mountroot(struct device *, void (*)(struct device *));
int loadfirmware(const char *, u_char **, size_t *);
