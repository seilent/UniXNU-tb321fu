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
#include "Join.h"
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
static int (*newstate)(struct ieee80211com *, enum ieee80211_state, int);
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
chip_newstate(struct ieee80211com *ic, enum ieee80211_state state, int management)
{
	if (state == IEEE80211_S_AUTH) {
		wifiJoinTry();
	}
	return newstate(ic, state, management);
}

static int
chip_networks(void)
{
	const struct wifi_known *known;
	struct ieee80211_join join;
	struct ifreq request;
	int error = 0;

	newstate = chip->sc_newstate;
	chip->sc_newstate = chip_newstate;
	memset(&request, 0, sizeof(request));
	request.ifr_data = (caddr_t)&join;
	for (unsigned int index = 0; error == 0 && (known = wifiKnown(index)) != NULL; index++) {
		memset(&join, 0, sizeof(join));
		join.i_len = known->bytes;
		memcpy(join.i_nwid, known->name, known->bytes);
		join.i_flags = IEEE80211_JOIN_WPA | IEEE80211_JOIN_WPAPSK;
		join.i_wpaparams.i_enabled = 1;
		join.i_wpaparams.i_protos = IEEE80211_WPA_PROTO_WPA2;
		join.i_wpaparams.i_akms = IEEE80211_WPA_AKM_PSK;
		join.i_wpaparams.i_ciphers = IEEE80211_WPA_CIPHER_CCMP;
		join.i_wpapsk.i_enabled = 1;
		memcpy(join.i_wpapsk.i_psk, known->key, sizeof(join.i_wpapsk.i_psk));
		error = qwz_ioctl(&chip->sc_ic.ic_if, SIOCS80211JOIN, (caddr_t)&request);
	}
	explicit_bzero(&join, sizeof(join));
	wifiKnownForget();
	return error;
}

void
wifiForget(void)
{
	struct ieee80211com *ic;
	struct ieee80211_ess *ess;

	if (chip == NULL) {
		return;
	}
	ic = &chip->sc_ic;
	TAILQ_FOREACH(ess, &ic->ic_ess, ess_next) {
		explicit_bzero(ess->psk, sizeof(ess->psk));
	}
	explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
	if (ic->ic_bss != NULL) {
		explicit_bzero(ic->ic_bss->ni_pmk, sizeof(ic->ic_bss->ni_pmk));
	}
}

void
wifiStationDown(void)
{
	struct ifnet *const ifp = &chip->sc_ic.ic_if;

	ifp->if_flags &= ~IFF_UP;
	(void)qwz_ioctl(ifp, SIOCSIFFLAGS, NULL);
}

int
wifiStationUp(void)
{
	struct ifnet *const ifp = &chip->sc_ic.ic_if;

	ifp->if_flags |= IFF_UP;
	return qwz_ioctl(ifp, SIOCSIFFLAGS, NULL);
}

static int
chip_station(enum wifi_level level)
{
	int error = level >= WIFI_JOIN ? chip_networks() : 0;

	if (error == 0) {
		error = level < WIFI_SCAN ? qwz_init(&chip->sc_ic.ic_if) : wifiStationUp();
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
		error = chip_station(level);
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
	wifiStationDown();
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
