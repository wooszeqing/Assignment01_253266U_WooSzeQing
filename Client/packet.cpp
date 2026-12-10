#include "packet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#pragma comment(lib, "Ws2_32.lib")

// ---------------------------------------------------------------- builder
int packet_add_data(char Buffer[], const char DataName[], const int Value)
{
	size_t Len = strlen(Buffer);
	if (Len >= MAX_PACKET_SIZE) return -1;

	const char* Fmt = Len ? " %s=%d" : "%s=%d";
	int Written = snprintf(Buffer + Len, MAX_PACKET_SIZE - Len, Fmt, DataName, Value);
	if (Written < 0 || (size_t)Written >= MAX_PACKET_SIZE - Len)
	{
		Buffer[Len] = '\0';   // undo partial write
		return -1;
	}
	return (int)strlen(Buffer);
}

int packet_add_data(char Buffer[], const char DataName[], const char Value[])
{
	size_t Len = strlen(Buffer);
	if (Len >= MAX_PACKET_SIZE) return -1;

	const char* Fmt = Len ? " %s=\"%s\"" : "%s=\"%s\"";
	int Written = snprintf(Buffer + Len, MAX_PACKET_SIZE - Len, Fmt, DataName, Value);
	if (Written < 0 || (size_t)Written >= MAX_PACKET_SIZE - Len)
	{
		Buffer[Len] = '\0';
		return -1;
	}
	return (int)strlen(Buffer);
}

// ----------------------------------------------------------------- parser
static int packet_parser_get_data(const char Packet[], const char DataName[],
	std::string& DataString)
{
	DataString.clear();
	size_t NameLen = strlen(DataName);
	const char* Pos = Packet;

	while (NULL != (Pos = strstr(Pos, DataName)))
	{
		bool StartOK = (Pos == Packet) || (Pos[-1] == ' ');
		if (StartOK && Pos[NameLen] == '=') break;
		Pos += NameLen;
	}
	if (NULL == Pos) return 0;

	Pos += NameLen + 1;

	if (*Pos == '"')
	{
		++Pos;
		while (*Pos != '\0' && *Pos != '"')
			DataString.push_back(*Pos++);
	}
	else
	{
		while (*Pos != '\0' && *Pos != ' ' && *Pos != '>' && *Pos != '\n')
			DataString.push_back(*Pos++);
	}
	return atoi(DataString.c_str());
}

int packet_parser_data(const char Packet[], const char DataName[])
{
	std::string DataString;
	return packet_parser_get_data(Packet, DataName, DataString);
}

int packet_parser_data(const char Packet[], const char DataName[],
	char ReturnData[], int& ReturnSize)
{
	std::string DataString;
	packet_parser_get_data(Packet, DataName, DataString);

	if (DataString.empty() || (int)DataString.size() >= ReturnSize)
	{
		if (ReturnSize > 0) ReturnData[0] = '\0';
		ReturnSize = 0;
		return 0;
	}
	strcpy_s(ReturnData, ReturnSize, DataString.c_str());
	ReturnSize = (int)DataString.size();
	return ReturnSize;
}

// ---------------------------------------------------------------- encoder
int packet_encode(char Packet[], const int MaxBufferSize, const char PacketID[],
	const char PacketData[], const int PacketDataLength)
{
	int IDLen = (int)strlen(PacketID);
	if (IDLen <= 0 || IDLen > MAX_ID_SIZE) return -1;
	if (PacketDataLength < 0 || PacketDataLength > 999) return -1;

	int Total = IDLen + PacketDataLength + 7;      // < ID 000 data >
	if (Total + 1 > MaxBufferSize) return -1;      // +1 for '\0'

	sprintf_s(Packet, MaxBufferSize, "<%s %03d %.*s>",
		PacketID, PacketDataLength, PacketDataLength, PacketData);
	return Total;
}

// ---------------------------------------------------------------- decoder
static bool three_digits(const char* P)
{
	return isdigit((unsigned char)P[0]) && isdigit((unsigned char)P[1]) &&
		isdigit((unsigned char)P[2]);
}

int packet_decode(const char Packet[], char PacketID[], int& PacketIDLength,
	char PacketData[], int& PacketDataLength)
{
	PacketIDLength = PacketDataLength = 0;
	int Len = (int)strlen(Packet);
	if (Len < 8 || Packet[0] != '<' || Packet[Len - 1] != '>') return -1;

	int Pos = 1;
	while (Pos < Len && Packet[Pos] != ' ') ++Pos;
	int IDLen = Pos - 1;
	if (IDLen <= 0 || IDLen > MAX_ID_SIZE || Pos + 5 > Len) return -1;

	if (!three_digits(&Packet[Pos + 1]) || Packet[Pos + 4] != ' ') return -1;
	int Size = atoi(&Packet[Pos + 1]);

	int DataStart = Pos + 5;
	int DataLen = (Len - 1) - DataStart;
	if (DataLen < 0 || DataLen != Size || DataLen >= MAX_PACKET_SIZE) return -1;

	memcpy(PacketID, &Packet[1], IDLen);
	PacketID[IDLen] = '\0';
	memcpy(PacketData, &Packet[DataStart], DataLen);
	PacketData[DataLen] = '\0';

	PacketIDLength = IDLen;
	PacketDataLength = DataLen;
	return DataLen;
}

// ------------------------------------------------------------ stream framing
int packet_extract(std::string& Stream, char Packet[], int MaxSize)
{
	if (Stream.size() > 8192) Stream.clear();   // never legitimate, drop garbage

	while (true)
	{
		size_t Start = Stream.find('<');
		if (Start == std::string::npos) { Stream.clear(); return 0; }
		if (Start > 0) Stream.erase(0, Start);

		size_t Sp = Stream.find(' ');
		if (Sp == std::string::npos)
		{
			if (Stream.size() > MAX_ID_SIZE + 1) { Stream.erase(0, 1); continue; }
			return 0;                                   // wait for more bytes
		}
		size_t Next = Stream.find('<', 1);
		if (Sp < 2 || Sp > MAX_ID_SIZE + 1 || Next < Sp)
		{
			Stream.erase(0, 1);                         // bad header, skip this '<'
			continue;
		}
		if (Stream.size() < Sp + 5) return 0;
		if (!three_digits(&Stream[Sp + 1]) || Stream[Sp + 4] != ' ')
		{
			Stream.erase(0, 1);
			continue;
		}

		int DataLen = atoi(Stream.substr(Sp + 1, 3).c_str());
		size_t Total = Sp + 5 + DataLen + 1;
		if ((int)Total >= MaxSize) { Stream.erase(0, 1); continue; }
		if (Stream.size() < Total) return 0;            // packet not complete yet
		if (Stream[Total - 1] != '>') { Stream.erase(0, 1); continue; }

		memcpy(Packet, Stream.data(), Total);
		Packet[Total] = '\0';
		Stream.erase(0, Total);
		return (int)Total;
	}
}

// -------------------------------------------------------------- utilities
void packet_clean_text(char Text[])
{
	size_t Len = strlen(Text);
	if (Len > MAX_TEXT_LEN) { Text[MAX_TEXT_LEN] = '\0'; Len = MAX_TEXT_LEN; }
	for (size_t i = 0; i < Len; i++)
	{
		if (Text[i] == '"')                     Text[i] = '\'';
		else if ((unsigned char)Text[i] < 32)   Text[i] = ' ';
	}
}

bool packet_send(SOCKET Sock, const char PacketID[], const char PacketData[])
{
	char Packet[MAX_PACKET_SIZE];
	int Len = packet_encode(Packet, MAX_PACKET_SIZE, PacketID,
		PacketData, (int)strlen(PacketData));
	if (Len < 0) return false;

	int Sent = 0;
	while (Sent < Len)
	{
		int R = send(Sock, Packet + Sent, Len - Sent, 0);
		if (R == SOCKET_ERROR) return false;
		Sent += R;
	}
	return true;
}