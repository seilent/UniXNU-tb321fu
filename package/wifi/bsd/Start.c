// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/mbuf.h>
#include <sys/errno.h>
#include <sys/lock.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/systm.h>
#include <sys/malloc.h>
#include <sys/device.h>
#include <sys/endian.h>
#include <machine/bus.h>
#include <machine/intr.h>
#include <net/if.h>
#include <net/if_media.h>
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_radiotap.h>
#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>
#include <dev/pci/pcidevs.h>

#define BITS_PER_LONG 64
#define GENMASK(high, low) (((~0UL) >> (BITS_PER_LONG - (high) - 1)) & ((~0UL) << (low)))
#define BIT(at) (1UL << (at))
#define set_bit(at, word) ((word) |= 1 << (at))

#include <dev/ic/qwzreg.h>
#include <dev/ic/qwzvar.h>
#include "Inner.h"
#include "Scan.h"

#define CHIP_BOOT 0x28
#define CHIP_BOOT_STAGE 0x28
#define CHIP_CRASHED 3

extern const struct cfattach qwz_pci_ca;
int qwz_init(struct ifnet *);
int qwz_ioctl(struct ifnet *, u_long, caddr_t);
void qwz_free_firmware(struct qwz_softc *);
int qwz_core_init(struct qwz_softc *);
void qwz_core_init_cleanup(struct qwz_softc *, int);

static struct qwz_softc *chip;
static void (*attached)(struct device *);
static bool powered, ready;

void
config_mountroot(struct device *device, void (*function)(struct device *))
{
	attached = function;
}

static int
chip_attach(void)
{
	struct pci_attach_args arguments = {.pa_id = wifiConfigGet(0)};
	struct device *device;

	if (!qwz_pci_ca.ca_match(NULL, NULL, &arguments)) {
		return ENXIO;
	}
	device = malloc(qwz_pci_ca.ca_devsize, M_DEVBUF, M_WAITOK | M_ZERO);
	chip = (struct qwz_softc *)device;
	(void)strlcpy(device->dv_xname, "qwz0", sizeof(device->dv_xname));
	qwz_pci_ca.ca_attach(NULL, device, &arguments);
	if (attached == NULL) {
		return ENXIO;
	}
	for (int engine = 0; engine < chip->hw_params.ce_count; engine++) {
		if (!(qwz_ce_get_attr_flags(chip, engine) & CE_ATTR_DIS_INTR)) {
			chip->msi_ce_irqmask |= 1U << engine;
		}
	}
	wifiAddress(chip->sc_ic.ic_myaddr);
	return 0;
}

static int
chip_power(void)
{
	chip->fw_mode = ATH12K_FIRMWARE_MODE_NORMAL;
	chip->crypto_mode = ATH12K_CRYPT_MODE_HW;
	chip->frame_mode = ATH12K_HW_TXRX_NATIVE_WIFI;
	memset(&chip->qrtr_server, 0, sizeof(chip->qrtr_server));
	chip->qrtr_server.node = QRTR_NODE_BCAST;
	set_bit(ATH12K_FLAG_QMI_FAIL, chip->sc_flags);
	powered = qwz_core_init(chip) == 0;
	return powered ? 0 : EIO;
}

static int
chip_firmware(void)
{
	attached((struct device *)chip);
	return chip->attached ? 0 : EIO;
}

static int
chip_station(bool up)
{
	struct ifnet *const ifp = &chip->sc_ic.ic_if;
	int error;

	if (up) {
		ifp->if_flags |= IFF_UP;
		error = qwz_ioctl(ifp, SIOCSIFFLAGS, NULL);
	} else {
		error = qwz_init(ifp);
	}
	ready = error == 0;
	return error;
}

void
wifiStart(enum wifi_level level, struct wifi_result *result)
{
	int error = chip_attach();

	if (error == 0) {
		error = level == WIFI_MHI ? chip_power() : chip_firmware();
	}
	if (error == 0 && level >= WIFI_STATION) {
		error = chip_station(level >= WIFI_SCAN);
	}
	result->error = error;
	if (chip == NULL) {
		return;
	}
	result->chip = chip->qmi_target.chip_id;
	result->board = chip->qmi_target.board_id;
	result->soc = chip->qmi_target.soc_id;
	result->firmware = chip->qmi_target.fw_version;
	for (unsigned int index = 0; index < nitems(chip->sc_ic.ic_channels); index++) {
		result->channels += chip->sc_ic.ic_channels[index].ic_flags != 0;
	}
}

const char *
wifiFault(void)
{
	uint32_t boot;

	if (chip == NULL) {
		return NULL;
	}
	boot = bus_space_read_4(NULL, 0, CHIP_BOOT);
	if (boot == UINT32_MAX) {
		return NULL;
	}
	return bus_space_read_4(NULL, 0, boot + CHIP_BOOT_STAGE) == CHIP_CRASHED ? "firmware crashed" : NULL;
}

void
wifiScanDown(void)
{
	struct ifnet *const ifp = &chip->sc_ic.ic_if;

	ifp->if_flags &= ~IFF_UP;
	(void)qwz_ioctl(ifp, SIOCSIFFLAGS, NULL);
	wifiReport();
}

void
wifiStop(void)
{
	if (powered) {
		powered = false;
		qwz_core_init_cleanup(chip, 0);
	}
	if (ready) {
		ready = false;
		if (chip->sc_ic.ic_if.if_flags & IFF_RUNNING) {
			wifiScanDown();
		}
		qwz_core_deinit(chip);
	}
	if (chip != NULL) {
		qwz_free_firmware(chip);
	}
}
