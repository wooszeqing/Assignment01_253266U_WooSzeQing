#include "packetClient.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#pragma comment(lib, "Ws2_32.lib")

// Builder: appends NAME=value or NAME="text". Returns new length, -1 if it won't fit.
static int add_field(char Buf[], const char Field[])
{
	size_t Len = strlen(Buf);
	if (Len >= MAX_PACKET_SIZE) return -1;
	int W = snprintf(Buf + Len, MAX_PACKET_SIZE - Len, Len ? " %s" : "%s", Field);
	if (W < 0 || (size_t)W >= MAX_PACKET_SIZE - Len) { Buf[Len] = '\0'; return -1; }
	return (int)(Len + W);
}
int packet_add_data(char Buf[], const char Name[], const int Value)
{
	char F[MAX_PACKET_SIZE];
	snprintf(F, sizeof(F), "%s=%d", Name, Value);
	return add_field(Buf, F);
}
int packet_add_data(char Buf[], const char Name[], const char Value[])
{
	char F[MAX_PACKET_SIZE];
	int W = snprintf(F, sizeof(F), "%s=\"%s\"", Name, Value);
	return (W < 0 || W >= (int)sizeof(F)) ? -1 : add_field(Buf, F);
}

// Parser
static int get_data(const char P[], const char Name[], std::string& S)
{
	S.clear();
	size_t N = strlen(Name);
	const char* Pos = P;
	while ((Pos = strstr(Pos, Name)) && !((Pos == P || Pos[-1] == ' ') && Pos[N] == '='))
		Pos += N;
	if (!Pos) return 0;
	Pos += N + 1;
	if (*Pos == '"') { while (*++Pos && *Pos != '"') S += *Pos; }
	else while (*Pos && *Pos != ' ' && *Pos != '>' && *Pos != '\n') S += *Pos++;
	return atoi(S.c_str());
}
int packet_parser_data(const char P[], const char Name[])
{
	std::string S;
	return get_data(P, Name, S);
}
int packet_parser_data(const char P[], const char Name[], char Out[], int& Size)
{
	std::string S;
	get_data(P, Name, S);
	if (S.empty() || (int)S.size() >= Size) { if (Size > 0) Out[0] = '\0'; Size = 0; return 0; }
	memcpy(Out, S.c_str(), S.size() + 1);
	return Size = (int)S.size();
}

// Encoder / decoder:  <ID 044 data>
int packet_encode(char P[], const int Max, const char ID[], const char Data[], const int DataLen)
{
	int IDLen = (int)strlen(ID);
	if (IDLen <= 0 || IDLen > MAX_ID_SIZE || DataLen < 0 || DataLen > 999) return -1;
	int Total = IDLen + DataLen + 7;
	if (Total + 1 > Max) return -1;
	snprintf(P, Max, "<%s %03d %.*s>", ID, DataLen, DataLen, Data);
	return Total;
}
static bool three_digits(const char* P)
{
	return isdigit((unsigned char)P[0]) && isdigit((unsigned char)P[1]) && isdigit((unsigned char)P[2]);
}
int packet_decode(const char P[], char ID[], int& IDLen, char Data[], int& DataLen)
{
	IDLen = DataLen = 0;
	int Len = (int)strlen(P);
	if (Len < 8 || P[0] != '<' || P[Len - 1] != '>') return -1;
	int Pos = 1;
	while (Pos < Len && P[Pos] != ' ') ++Pos;
	int IL = Pos - 1, Start = Pos + 5, DL = Len - 1 - Start;
	if (IL <= 0 || IL > MAX_ID_SIZE || Start > Len || !three_digits(P + Pos + 1) ||
		P[Pos + 4] != ' ' || DL < 0 || DL != atoi(P + Pos + 1) || DL >= MAX_PACKET_SIZE) return -1;
	memcpy(ID, P + 1, IL);        ID[IL] = '\0';
	memcpy(Data, P + Start, DL);  Data[DL] = '\0';
	IDLen = IL; DataLen = DL;
	return DL;
}

// Stream framing: pulls ONE complete packet out of the received bytes (0 = need more).
int packet_extract(std::string& S, char P[], int MaxSize)
{
	if (S.size() > 8192) S.clear();
	while (true)
	{
		size_t Start = S.find('<');
		if (Start == std::string::npos) { S.clear(); return 0; }
		S.erase(0, Start);
		size_t Sp = S.find(' ');
		if (Sp == std::string::npos)
		{
			if (S.size() > MAX_ID_SIZE + 1) { S.erase(0, 1); continue; }
			return 0;
		}
		if (Sp < 2 || Sp > MAX_ID_SIZE + 1 || S.find('<', 1) < Sp) { S.erase(0, 1); continue; }
		if (S.size() < Sp + 5) return 0;
		if (!three_digits(&S[Sp + 1]) || S[Sp + 4] != ' ') { S.erase(0, 1); continue; }
		size_t Total = Sp + 6 + atoi(S.substr(Sp + 1, 3).c_str());
		if ((int)Total >= MaxSize) { S.erase(0, 1); continue; }
		if (S.size() < Total) return 0;
		if (S[Total - 1] != '>') { S.erase(0, 1); continue; }
		memcpy(P, S.data(), Total);  P[Total] = '\0';
		S.erase(0, Total);
		return (int)Total;
	}
}

// Utilities
void packet_clean_text(char T[])
{
	if (strlen(T) > MAX_TEXT_LEN) T[MAX_TEXT_LEN] = '\0';
	for (; *T; T++)
		if (*T == '"') *T = '\'';
		else if ((unsigned char)*T < 32) *T = ' ';
}
bool packet_send(SOCKET Sock, const char ID[], const char Data[])
{
	char P[MAX_PACKET_SIZE];
	int Len = packet_encode(P, MAX_PACKET_SIZE, ID, Data, (int)strlen(Data));
	for (int Sent = 0, R; Sent < Len; Sent += R)
		if ((R = send(Sock, P + Sent, Len - Sent, 0)) == SOCKET_ERROR) return false;
	return Len >= 0;
}
