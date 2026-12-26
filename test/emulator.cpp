/*
 * The network of the Espressif edition of QEMU, for tests without a board. test/run.mjs copies this file into the sketch
 * of its test build. The chip has no Wi-Fi there, but an OpenCores network card.
 */
#include "home.h"
#include "web.h"
#include <Network.h>
#include <esp_heap_caps.h>
#include <lwip/dns.h>
#include <lwip/etharp.h>
#include <lwip/netif.h>
#include <lwip/tcpip.h>
#include <netif/ethernet.h>

#define CARD        0x3FF69000UL
#define REGISTER(n) (*(volatile uint32_t *)(CARD + (n)))
#define SENDERS     4
#define RECEIVERS   16
#define FRAME       1536
#define BALLAST     27

struct Slot {

  volatile uint16_t flags, length;
  uint8_t *volatile data;
};

static Slot *const   g_slots = (Slot *)(CARD + 0x400);
static struct netif  g_card;
static volatile bool g_isUp;

static err_t sendFrame(struct netif *, struct pbuf *frame) {

  static int next;
  Slot &slot = g_slots[next];

  while (slot.flags & 0x8000)
    delay(1);

  pbuf_copy_partial(frame, slot.data, frame->tot_len, 0);
  slot.length = max((int)frame->tot_len, 60);
  next = (next + 1) % SENDERS;
  slot.flags = 0x8000 | 0x1800 | (&slot == &g_slots[SENDERS - 1] ? 0x2000 : 0);

  return ERR_OK;
}

static void receiveTask(void *) {

  int next = 0;

  while (true) {

    Slot &slot = g_slots[SENDERS + next];

    if (slot.flags & 0x8000) {

      delay(1);
      continue;
    }

    int length = slot.length - 4;
    struct pbuf *frame = length > 0 ? pbuf_alloc(PBUF_RAW, length, PBUF_RAM) : NULL;

    if (frame != NULL) {

      pbuf_take(frame, slot.data, length);

      if (tcpip_input(frame, &g_card) != ERR_OK)
        pbuf_free(frame);
    }

    slot.flags = 0x8000 | (next == RECEIVERS - 1 ? 0x2000 : 0);
    next = (next + 1) % RECEIVERS;
  }
}

static err_t openCard(struct netif *card) {

  static const uint8_t address[6] = { 0x52, 0x54, 0, 0x12, 0x34, 0x56 };

  card->name[0] = 'e';
  card->name[1] = 'n';
  card->mtu = 1500;
  card->hwaddr_len = 6;
  memcpy(card->hwaddr, address, 6);
  card->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_LINK_UP;
  card->output = etharp_output;
  card->linkoutput = sendFrame;

  REGISTER(0) = 0x800;
  REGISTER(0) = 0;
  REGISTER(0x20) = SENDERS;
  REGISTER(0x40) = address[2] << 24 | address[3] << 16 | address[4] << 8 | address[5];
  REGISTER(0x44) = address[0] << 8 | address[1];

  for (int i = 0; i < SENDERS + RECEIVERS; i++) {

    g_slots[i].data = (uint8_t *)heap_caps_malloc(FRAME, MALLOC_CAP_DMA);
    g_slots[i].flags = i < SENDERS ? 0 : 0x8000 | (i == SENDERS + RECEIVERS - 1 ? 0x2000 : 0);
  }

  REGISTER(0) = 0x2000 | 0x8000 | 0x20 | 3;

  return ERR_OK;
}

static void addCard(void *) {

  ip4_addr_t own, mask, gateway;
  ip_addr_t names;

  IP4_ADDR(&own, 10, 0, 2, 15);
  IP4_ADDR(&mask, 255, 255, 255, 0);
  IP4_ADDR(&gateway, 10, 0, 2, 2);
  IP_ADDR4(&names, 10, 0, 2, 3);

  netif_add(&g_card, &own, &mask, &gateway, NULL, openCard, ethernet_input);
  netif_set_default(&g_card);
  netif_set_up(&g_card);
  dns_setserver(0, &names);
  g_isUp = true;
}

/* Tells how much memory is left, in total and on the stacks, so that the tests can see how close it gets */
static void memoryTask(void *) {

  static TaskStatus_t tasks[24];

  for (int turn = 0; true; turn++) {

    if (turn % 4 == 3) {

      UBaseType_t count = uxTaskGetSystemState(tasks, 24, NULL);

      for (UBaseType_t i = 0; i < count; i++)
        Serial.printf("Stack of %s %u left\n", tasks[i].pcTaskName, (unsigned)tasks[i].usStackHighWaterMark);
    }

    Serial.printf("Memory %u free, %u in one piece, %u at least\n", freeMemory(), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), leastMemory());
    delay(500);
  }
}

void startNetwork() {

  Serial.printf("Memory %u before the network\n", freeMemory());

  /*
   * On a board Wi-Fi takes 46 KB together with the tasks of the network, and its variables another 19 KB. The frames
   * above are 31 KB of that, the tasks 15 KB, and 8 KB more stand for what is on its way.
   */
  volatile void *ballast = malloc(BALLAST * 1024);

  (void)ballast;
  Network.begin();
  tcpip_callback(addCard, NULL);

  while (!g_isUp)
    delay(5);

  xTaskCreate(receiveTask, "card", 3072, NULL, 18, NULL);
  xTaskCreate(memoryTask, "memory", 3072, NULL, 3, NULL);
}

bool hasNetwork() {

  return g_isUp;
}

String homeAddress() {

  return "10.0.2.15";
}

void openSetupNetwork(String &name, String &password) {

  name = "RetroNET-test";
  password = "test";
  startNetwork();
}

String listNetworks() {

  return "First\nSecond\n";
}
