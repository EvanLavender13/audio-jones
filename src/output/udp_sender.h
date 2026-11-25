// UDP sender: streams RGB frames to an LED controller as DDP packets over IPv4
#ifndef UDP_SENDER_H
#define UDP_SENDER_H

#include <stdbool.h>

typedef struct UdpSender UdpSender;

// Start sockets and open a non-blocking UDP socket; NULL on failure
UdpSender *UdpSenderInit(void);

// Close the socket, shut down sockets, and free the sender
void UdpSenderUninit(UdpSender *sender);

// Set the destination from an IPv4 literal and port; false if invalid
bool UdpSenderSetTarget(UdpSender *sender, const char *host, int port);

// Send one RGB frame as DDP packets with push on the last packet
bool UdpSenderSendDdpFrame(UdpSender *sender, const unsigned char *rgb,
                           int byteCount);

#endif // UDP_SENDER_H
