// SPDX-License-Identifier: GPL-2.0-only
/* One PCI driver for the Longtimetech Linux backends. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/slab.h>
#include "classic.h"
#include "hws_config.h"

#define CLASSIC_ID(v, d, sv, sd, ops) \
	{ PCI_DEVICE_SUB(v, d, sv, sd), .driver_data = (kernel_ulong_t)&(ops) }

/* Preserve subsystem matching, including the distinct AHD subdevice. */
static const struct pci_device_id classic_ids[] = {
	CLASSIC_ID(0x1F33, 0x6502, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x1F33, 0x6524, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x1F33, 0x8504, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x1F33, 0x8524, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x1F33, 0x8534, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x1F33, 0x8554, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x6504, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x8501, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x8504, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x8512, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x8521, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x8524, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x8532, 0x8888, 0x0007, classic_video),
	CLASSIC_ID(0x8888, 0x9534, 0x8888, 0x0007, classic_video),

	CLASSIC_ID(0x1F33, 0x8581, 0x8888, 0x0007, classic_uhd),
	CLASSIC_ID(0x8888, 0x8581, 0x8888, 0x0007, classic_uhd),
	CLASSIC_ID(0x8888, 0x8591, 0x8888, 0x0007, classic_uhd),
	CLASSIC_ID(0x8888, 0x85A1, 0x8888, 0x0007, classic_uhd),

	CLASSIC_ID(0x8888, 0x5502, 0x8888, 0x0008, classic_ahd),
	CLASSIC_ID(0x8888, 0x5504, 0x8888, 0x0008, classic_ahd),
	CLASSIC_ID(0x8888, 0x8508, 0x8888, 0x0008, classic_ahd8),

	/* HwsSDVideo.inf specifies VEN/DEV only. No SD subsystem IDs supplied. */
	CLASSIC_ID(0x8888, 0x5301, PCI_ANY_ID, PCI_ANY_ID, classic_sd),
	CLASSIC_ID(0x8888, 0x5304, PCI_ANY_ID, PCI_ANY_ID, classic_sd),
	{ }
};
MODULE_DEVICE_TABLE(pci, classic_ids);

static void classic_release_pci(struct classic_card *card)
{
	pci_set_drvdata(card->pdev, NULL);
	pci_clear_master(card->pdev);
	iounmap(card->bar0);
	pci_release_region(card->pdev, 0);
	pci_disable_device(card->pdev);
}

static int classic_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct classic_card *card;
	int ret;

	/* Never use a dynamic ID or driver override as a backend pointer. */
	id = pci_match_id(classic_ids, pdev);
	if (!id)
		return -ENODEV;

	card = devm_kzalloc(&pdev->dev, sizeof(*card), GFP_KERNEL);
	if (!card)
		return -ENOMEM;
	card->pdev = pdev;
	card->backend = (const struct classic_backend *)id->driver_data;

	ret = pci_enable_device(pdev);
	if (ret)
		return ret;
	if (!(pci_resource_flags(pdev, 0) & IORESOURCE_MEM) ||
	    !pci_resource_len(pdev, 0)) {
		ret = -ENODEV;
		goto disable;
	}
	ret = pci_request_region(pdev, 0, KBUILD_MODNAME);
	if (ret)
		goto disable;

	card->bar0 = ioremap(pci_resource_start(pdev, 0), pci_resource_len(pdev, 0));
	if (!card->bar0) {
		pci_release_region(pdev, 0);
		ret = -ENOMEM;
		goto disable;
	}

	pcie_capability_set_word(pdev, PCI_EXP_DEVCTL, PCI_EXP_DEVCTL_RELAX_EN);
	pci_set_master(pdev);
#ifdef CONFIG_ARCH_TI816X
	pcie_set_readrq(pdev, 128);
#endif
	pci_set_drvdata(pdev, card);
	ret = card->backend->start(card);
	if (ret) {
		dev_err(&pdev->dev, "%s startup failed (%d)\n", card->backend->name, ret);
		classic_release_pci(card);
	}
	return ret;

disable:
	pci_disable_device(pdev);
	return ret;
}

static void classic_remove(struct pci_dev *pdev)
{
	struct classic_card *card = pci_get_drvdata(pdev);

	dev_info(&pdev->dev, "%s remove begin\n", card->backend->name);
	card->backend->stop(card);
	classic_release_pci(card);
	dev_info(&pdev->dev, "remove complete\n");
}

static struct pci_driver classic_driver = {
	.name = KBUILD_MODNAME,
	.id_table = classic_ids,
	.probe = classic_probe,
	.remove = classic_remove,
};
module_pci_driver(classic_driver);

MODULE_DESCRIPTION("Longtimetech HwsClassic V4L2 and ALSA capture driver");
MODULE_AUTHOR("Alex Liu <alex.liu@longtimetech.com>");
MODULE_LICENSE("GPL");
MODULE_VERSION(HWS_CLASSIC_VERSION);
MODULE_INFO(videolive, __stringify(VideoLive));
