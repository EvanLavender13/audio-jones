// Windows headers must be configured before any include can pull them in
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// inet_pton requires Vista-level APIs on MinGW-w64
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include "udp_sender.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <stdlib.h>
#include <string.h>

#define DDP_HEADER_LEN 10
#define DDP_MAX_DATA 1440 // 480 pixels
#define DDP_FLAGS_VER1 0x40
#define DDP_FLAGS_PUSH 0x01
#define DDP_TYPE_RGB24 0x0B
#define DDP_ID_DISPLAY 1

#define UDP_PORT_MIN 1
#define UDP_PORT_MAX 65535

struct UdpSender {
  SOCKET socket;
  struct sockaddr_in dest;
  bool hasTarget;
};

UdpSender *UdpSenderInit(void) {
  WSADATA wsaData;
  if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
    return NULL;
  }

  const SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock == INVALID_SOCKET) {
    WSACleanup();
    return NULL;
  }

  u_long nonBlocking = 1;
  if (ioctlsocket(sock, FIONBIO, &nonBlocking) != 0) {
    closesocket(sock);
    WSACleanup();
    return NULL;
  }

  UdpSender *sender = static_cast<UdpSender *>(calloc(1, sizeof(UdpSender)));
  if (sender == NULL) {
    closesocket(sock);
    WSACleanup();
    return NULL;
  }

  sender->socket = sock;
  return sender;
}

void UdpSenderUninit(UdpSender *sender) {
  if (sender == NULL) {
    return;
  }
  closesocket(sender->socket);
  WSACleanup();
  free(sender);
}

bool UdpSenderSetTarget(UdpSender *sender, const char *host, int port) {
  if (sender == NULL) {
    return false;
  }
  sender->hasTarget = false;

  if (host == NULL || host[0] == '\0') {
    return false;
  }
  if (port < UDP_PORT_MIN || port > UDP_PORT_MAX) {
    return false;
  }

  struct sockaddr_in dest;
  memset(&dest, 0, sizeof(dest));
  dest.sin_family = AF_INET;
  dest.sin_port = htons(static_cast<u_short>(port));
  if (inet_pton(AF_INET, host, &dest.sin_addr) != 1) {
    return false;
  }

  sender->dest = dest;
  sender->hasTarget = true;
  return true;
}

static void WriteDdpHeader(unsigned char *packet, bool push, int offset,
                           int length) {
  const unsigned int off = static_cast<unsigned int>(offset);
  const unsigned int len = static_cast<unsigned int>(length);
  packet[0] = push ? (DDP_FLAGS_VER1 | DDP_FLAGS_PUSH) : DDP_FLAGS_VER1;
  packet[1] = 0;
  packet[2] = DDP_TYPE_RGB24;
  packet[3] = DDP_ID_DISPLAY;
  packet[4] = static_cast<unsigned char>((off >> 24) & 0xFF);
  packet[5] = static_cast<unsigned char>((off >> 16) & 0xFF);
  packet[6] = static_cast<unsigned char>((off >> 8) & 0xFF);
  packet[7] = static_cast<unsigned char>(off & 0xFF);
  packet[8] = static_cast<unsigned char>((len >> 8) & 0xFF);
  packet[9] = static_cast<unsigned char>(len & 0xFF);
}

bool UdpSenderSendDdpFrame(UdpSender *sender, const unsigned char *rgb,
                           int byteCount) {
  if (sender == NULL || !sender->hasTarget) {
    return false;
  }
  if (rgb == NULL || byteCount <= 0) {
    return false;
  }

  unsigned char packet[DDP_HEADER_LEN + DDP_MAX_DATA];
  int offset = 0;
  while (offset < byteCount) {
    const int remaining = byteCount - offset;
    const int chunk = remaining < DDP_MAX_DATA ? remaining : DDP_MAX_DATA;
    const bool push = (offset + chunk) >= byteCount;

    WriteDdpHeader(packet, push, offset, chunk);
    memcpy(packet + DDP_HEADER_LEN, rgb + offset, static_cast<size_t>(chunk));

    const int sent =
        sendto(sender->socket, reinterpret_cast<const char *>(packet),
               DDP_HEADER_LEN + chunk, 0,
               reinterpret_cast<const struct sockaddr *>(&sender->dest),
               static_cast<int>(sizeof(sender->dest)));
    if (sent == SOCKET_ERROR) {
      // Full send buffer drops the frame; the next frame supersedes it
      return WSAGetLastError() == WSAEWOULDBLOCK;
    }

    offset += chunk;
  }

  return true;
}
