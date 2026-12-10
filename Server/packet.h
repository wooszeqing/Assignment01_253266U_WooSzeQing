#pragma once
#include <winsock2.h>
#include <string>

#define MAX_PACKET_SIZE 1100   // every packet/data buffer must be this big
#define MAX_ID_SIZE     32
#define MAX_TEXT_LEN    500    // longest chat text

// Builder: appends  NAME=value  (or NAME="text") to Buffer. Returns length, -1 on error.
int  packet_add_data(char Buffer[], const char DataName[], const int Value);
int  packet_add_data(char Buffer[], const char DataName[], const char Value[]);

// Parser: number version returns the value (0 if missing).
int  packet_parser_data(const char Packet[], const char DataName[]);
// String version: ReturnSize in = buffer size, out = string length.
int  packet_parser_data(const char Packet[], const char DataName[],
    char ReturnData[], int& ReturnSize);

// Encoder / decoder:  <ID 044 data>
int  packet_encode(char Packet[], const int MaxBufferSize, const char PacketID[],
    const char PacketData[], const int PacketDataLength);
int  packet_decode(const char Packet[], char PacketID[], int& PacketIDLength,
    char PacketData[], int& PacketDataLength);

// Stream framing: pulls ONE complete packet out of the received bytes.
// Returns packet length, or 0 if more data is needed.
int  packet_extract(std::string& Stream, char Packet[], int MaxSize);

// Makes user text safe to put inside a packet (no quotes/control chars, max length).
void packet_clean_text(char Text[]);

// Encode + send the whole packet. Returns false on failure.
bool packet_send(SOCKET Sock, const char PacketID[], const char PacketData[]);