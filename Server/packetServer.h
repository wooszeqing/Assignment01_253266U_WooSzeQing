#pragma once
#include <winsock2.h>
#include <string>

#define MAX_PACKET_SIZE 1100
#define MAX_ID_SIZE     32
#define MAX_TEXT_LEN    500

int  packet_add_data(char Buf[], const char Name[], const int Value);
int  packet_add_data(char Buf[], const char Name[], const char Value[]);
int  packet_parser_data(const char P[], const char Name[]);
int  packet_parser_data(const char P[], const char Name[], char Out[], int& Size);
int  packet_encode(char P[], const int Max, const char ID[], const char Data[], const int DataLen);
int  packet_decode(const char P[], char ID[], int& IDLen, char Data[], int& DataLen);
int  packet_extract(std::string& S, char P[], int MaxSize);
void packet_clean_text(char T[]);
bool packet_send(SOCKET Sock, const char ID[], const char Data[]);