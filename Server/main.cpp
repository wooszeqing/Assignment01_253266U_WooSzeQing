#include <winsock2.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <map>
#include <string>
#include <set>


#pragma comment(lib, "Ws2_32.lib")

#define PORT_NUMBER 7890
#define RECV_SIZE   1024
#define MAX_PACKET_SIZE 1100
#define MAX_ID_SIZE     32
#define MAX_TEXT_LEN    500

// socket handle (= Session ID)  ->  bytes received but not yet a full packet
static std::map<SOCKET, std::string> g_Clients;

static std::map<SOCKET, std::string> g_Room;

static std::map<std::string, SOCKET>      g_RoomMaster;  // room -> master's session ID
static std::map<std::string, std::string> g_RoomPass;    // room -> password

static std::map<std::string, std::set<SOCKET>> g_RoomBan;   // room -> kicked session IDs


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


static void broadcast_room(const char* PacketID, const char* Data,
	const std::string& Room, SOCKET Except = INVALID_SOCKET)
{
	for (auto& C : g_Clients)
		if (C.first != Except && g_Room[C.first] == Room)
			packet_send(C.first, PacketID, Data);
}

// returns true if there is at least one client in the room.
static bool room_has_members(const std::string& Room)
{
	for (auto& R : g_Room)
		if (R.second == Room) return true;
	return false;
}

// call AFTER 'Left' is no longer in the room.
static void fix_master(const std::string& Room, SOCKET Left)
{
	auto M = g_RoomMaster.find(Room);
	if (M == g_RoomMaster.end() || M->second != Left) return;

	for (auto& C : g_Room)
	{
		if (C.second == Room)
		{
			M->second = C.first;                  // next person becomes master
			char Out[MAX_PACKET_SIZE];
			Out[0] = '\0';
			packet_add_data(Out, "ID", (int)C.first);
			broadcast_room("MASTER", Out, Room);
			return;
		}
	}
	g_RoomMaster.erase(M);                        // room is empty
	g_RoomPass.erase(Room);
	g_RoomBan.erase(Room);                        // forget kicks when the room empties
}

static const char HELP_TEXT[] =
	"Commands:\n"
	"  /help, /h                Show this help\n"
	"  /list, /l                List connected session IDs\n"
	"  /whisper ID msg, /w ID msg   Private message to one user\n"
	"  /join NAME [PASS]        Join (or create) a room; add the password if it has one\n"
	"  /pass WORD | /pass off   Room master only: set or remove the room password\n"
	"  /rooms, /r               List rooms and how many users are in each\n"
	"  /kick ID                 Room master only: remove a user from your room\n"
	"  /unkick ID               Room master only: let a kicked user rejoin your room\n"
	"  /lobby, /leave           Leave your room and go back to the lobby\n"
	"  /quit, /q                Leave the chat\n"
	"Any other text is sent to everyone.";

// ------------------------------------------------------------- helpers
static void broadcast(const char* PacketID, const char* Data, SOCKET Except = INVALID_SOCKET)
{
	for (auto& C : g_Clients)
		if (C.first != Except)
			packet_send(C.first, PacketID, Data);
}

static void send_error(SOCKET S, const char* Reason)
{
	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "RES", "ERROR");
	packet_add_data(Out, "REASON", Reason);
	packet_send(S, "ERROR", Out);
}

static void remove_client(SOCKET S, fd_set& Master)
{
	if (g_Clients.find(S) == g_Clients.end()) return;

	shutdown(S, SD_SEND);
	closesocket(S);
	FD_CLR(S, &Master);
	g_Clients.erase(S);
	std::string OldRoom = g_Room[S];  // save the old room before erasing
	g_Room.erase(S);				  // remove the client from the room mapping
	fix_master(OldRoom, S);			  // fix the room master if needed
	for (auto& B : g_RoomBan) B.second.erase(S);  // Windows can reuse socket numbers
	printf("Client left: Session ID %d (%d connected)\n", (int)S, (int)g_Clients.size());

	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "ID", (int)S);
	broadcast("LEFT", Out);
}

static void add_client(SOCKET C, fd_set& Master)
{
	FD_SET(C, &Master);
	g_Clients[C] = "";
	g_Room[C] = "lobby"; // Assign new clients to the "lobby" room by default
	printf("New client: Session ID %d (%d connected)\n", (int)C, (int)g_Clients.size());

	char Out[MAX_PACKET_SIZE];

	// 1. Welcome to the new client
	Out[0] = '\0';
	packet_add_data(Out, "ID", (int)C);
	packet_send(C, "WELCOME", Out);

	// 2. Tell the new client who is already here
	for (auto& Other : g_Clients)
	{
		if (Other.first == C) continue;
		Out[0] = '\0';
		packet_add_data(Out, "ID", (int)Other.first);
		packet_send(C, "ALREADY", Out);
	}

	// 3. Tell everybody else about the new client
	Out[0] = '\0';
	packet_add_data(Out, "ID", (int)C);
	broadcast("NEWCON", Out, C);
}

// ------------------------------------------------------- packet handlers
static void handle_chat(SOCKET S, const char* Data)
{
	char Text[MAX_PACKET_SIZE];
	int  Size = sizeof(Text);
	packet_parser_data(Data, "TXT", Text, Size);
	if (Size == 0) { send_error(S, "Empty message"); return; }
	packet_clean_text(Text);

	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "FROM", (int)S);
	packet_add_data(Out, "TXT", Text);
	broadcast_room("CHAT", Out, g_Room[S]);          // everyone, including the sender
}

static void handle_whisper(SOCKET S, const char* Data)
{
	int  To = packet_parser_data(Data, "TO");
	char Text[MAX_PACKET_SIZE];
	int  Size = sizeof(Text);
	packet_parser_data(Data, "TXT", Text, Size);

	const char* Reason = NULL;
	if (To <= 0 || Size == 0)                              Reason = "Bad whisper format";
	else if (To == (int)S)                                 Reason = "You cannot whisper to yourself";
	else if (g_Clients.find((SOCKET)To) == g_Clients.end()) Reason = "User not found";

	char Out[MAX_PACKET_SIZE];
	if (!Reason)
	{
		packet_clean_text(Text);
		Out[0] = '\0';
		packet_add_data(Out, "FROM", (int)S);
		packet_add_data(Out, "TXT", Text);
		if (!packet_send((SOCKET)To, "WHISPER", Out)) Reason = "Send failed";
	}

	Out[0] = '\0';
	packet_add_data(Out, "RES", Reason ? "FAIL" : "SUCCESS");
	packet_add_data(Out, "TO", To);
	if (Reason) packet_add_data(Out, "REASON", Reason);
	packet_send(S, "WHISPRES", Out);
}

static void handle_list(SOCKET S)
{
	std::string Ids;
	for (auto& C : g_Clients)
	{
		if (!Ids.empty()) Ids += ' ';
		Ids += std::to_string((int)C.first);
	}
	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "RES", "SUCCESS");
	packet_add_data(Out, "IDS", Ids.c_str());
	packet_send(S, "LIST", Out);
}

static void handle_help(SOCKET S)
{
	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "TXT", HELP_TEXT);
	packet_send(S, "HELP", Out);
}

// this function checks if the room name is valid (1-16 characters, letters, digits, or underscores)
static bool valid_room_name(const char* Name)
{
	size_t Len = strlen(Name);
	if (Len == 0 || Len > 16) return false;
	for (size_t i = 0; i < Len; i++)
		if (!isalnum((unsigned char)Name[i]) && Name[i] != '_') return false;
	return true;
}

// this function handles the JOIN command, allowing a client to join a room
static void handle_join(SOCKET S, const char* Data)
{
	char Name[MAX_PACKET_SIZE], Pass[MAX_PACKET_SIZE];
	int  NameSize = sizeof(Name), PassSize = sizeof(Pass);
	packet_parser_data(Data, "ROOM", Name, NameSize);
	packet_parser_data(Data, "PASS", Pass, PassSize);

	const char* Reason = NULL;
	if (NameSize == 0 || !valid_room_name(Name))
		Reason = "Room name must be 1-16 letters, digits or _";
	else if (g_Room[S] == Name)
		Reason = "You are already in that room";
	else if (g_RoomBan.count(Name) && g_RoomBan[Name].count(S))
		Reason = "You were kicked from that room";
	else if (room_has_members(Name) && g_RoomPass.count(Name) &&
		(PassSize == 0 || g_RoomPass[Name] != Pass))
		Reason = "Wrong or missing password";

	bool IsMaster = false;
	char Out[MAX_PACKET_SIZE];
	if (!Reason)
	{
		bool        IsNew = !room_has_members(Name);
		std::string Old = g_Room[S];

		Out[0] = '\0';
		packet_add_data(Out, "ID", (int)S);
		broadcast_room("ROOMLEFT", Out, Old, S);
		g_Room[S] = Name;
		fix_master(Old, S);

		if (IsNew && strcmp(Name, "lobby") != 0)
		{
			g_RoomMaster[Name] = S;
			g_RoomPass.erase(Name);
			IsMaster = true;
		}
		broadcast_room("ROOMJOIN", Out, Name, S);
	}

	Out[0] = '\0';
	packet_add_data(Out, "RES", Reason ? "FAIL" : "SUCCESS");
	if (Reason) packet_add_data(Out, "REASON", Reason);
	else
	{
		packet_add_data(Out, "ROOM", Name);
		packet_add_data(Out, "MASTER", IsMaster ? 1 : 0);
	}
	packet_send(S, "JOINRES", Out);
}

// this allows the room master to set or remove a password for the room
static void handle_setpass(SOCKET S, const char* Data)
{
	std::string Room = g_Room[S];
	char Pass[MAX_PACKET_SIZE];
	int  PassSize = sizeof(Pass);
	packet_parser_data(Data, "PASS", Pass, PassSize);

	const char* Reason = NULL;
	bool Remove = (PassSize == 0 || strcmp(Pass, "off") == 0);

	if (Room == "lobby")                         Reason = "The lobby has no room master";
	else if (g_RoomMaster[Room] != S)            Reason = "Only the room master can set a password";
	else if (!Remove && !valid_room_name(Pass))  Reason = "Password must be 1-16 letters, digits or _";

	if (!Reason)
	{
		if (Remove) g_RoomPass.erase(Room);
		else        g_RoomPass[Room] = Pass;
	}

	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "RES", Reason ? "FAIL" : "SUCCESS");
	if (Reason) packet_add_data(Out, "REASON", Reason);
	else        packet_add_data(Out, "STATE", Remove ? "OFF" : "ON");
	packet_send(S, "SETPASSRES", Out);
}

// this allows the room master to kick a user from the room
static void handle_kick(SOCKET S, const char* Data)
{
	int         Target = packet_parser_data(Data, "ID");
	std::string Room = g_Room[S];

	const char* Reason = NULL;
	if (Room == "lobby")                                  Reason = "The lobby has no room master";
	else if (g_RoomMaster[Room] != S)                     Reason = "Only the room master can kick";
	else if (Target <= 0)                                 Reason = "Bad user ID";
	else if (Target == (int)S)                            Reason = "You cannot kick yourself";
	else if (g_Room.find((SOCKET)Target) == g_Room.end()) Reason = "User not found";
	else if (g_Room[(SOCKET)Target] != Room)              Reason = "That user is not in your room";

	char Out[MAX_PACKET_SIZE];
	if (!Reason)
	{
		SOCKET T = (SOCKET)Target;
		g_RoomBan[Room].insert(T);

		Out[0] = '\0';
		packet_add_data(Out, "ID", Target);
		broadcast_room("ROOMLEFT", Out, Room, T);     // room hears them go
		g_Room[T] = "lobby";
		broadcast_room("ROOMJOIN", Out, "lobby", T);  // lobby hears them arrive

		Out[0] = '\0';
		packet_add_data(Out, "ROOM", Room.c_str());
		packet_add_data(Out, "BY", (int)S);
		packet_send(T, "KICKED", Out);                // tell the victim
	}

	Out[0] = '\0';
	packet_add_data(Out, "RES", Reason ? "FAIL" : "SUCCESS");
	packet_add_data(Out, "ID", Target);
	if (Reason) packet_add_data(Out, "REASON", Reason);
	packet_send(S, "KICKRES", Out);                   // answer to the master
}

static void handle_unkick(SOCKET S, const char* Data)
{
	int         Target = packet_parser_data(Data, "ID");
	std::string Room = g_Room[S];

	const char* Reason = NULL;
	if (Room == "lobby")                       Reason = "The lobby has no room master";
	else if (g_RoomMaster[Room] != S)          Reason = "Only the room master can unkick";
	else if (Target <= 0)                      Reason = "Bad user ID";
	else if (!g_RoomBan.count(Room) || !g_RoomBan[Room].count((SOCKET)Target))
		Reason = "That user is not banned from this room";

	char Out[MAX_PACKET_SIZE];
	if (!Reason)
	{
		g_RoomBan[Room].erase((SOCKET)Target);

		if (g_Clients.find((SOCKET)Target) != g_Clients.end())
		{
			Out[0] = '\0';
			packet_add_data(Out, "ROOM", Room.c_str());
			packet_add_data(Out, "BY", (int)S);
			packet_send((SOCKET)Target, "UNKICKED", Out);   // tell the user they may rejoin
		}
	}

	Out[0] = '\0';
	packet_add_data(Out, "RES", Reason ? "FAIL" : "SUCCESS");
	packet_add_data(Out, "ID", Target);
	if (Reason) packet_add_data(Out, "REASON", Reason);
	packet_send(S, "UNKICKRES", Out);
}

// this function handles the ROOMS command, listing all rooms and their user counts
static void handle_rooms(SOCKET S)
{
	std::map<std::string, int> Count;
	for (auto& R : g_Room) Count[R.second]++;

	std::string Txt;
	for (auto& R : Count)
	{
		if (!Txt.empty()) Txt += ' ';
		Txt += R.first + "(" + std::to_string(R.second) + ")";
	}

	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';
	packet_add_data(Out, "RES", "SUCCESS");
	packet_add_data(Out, "ROOMS", Txt.c_str());
	packet_send(S, "ROOMS", Out);
}

// Returns false if the client was removed (so the caller stops using it).
static bool handle_packet(SOCKET S, const char* Packet, fd_set& Master)
{
	char ID[MAX_PACKET_SIZE], Data[MAX_PACKET_SIZE];
	int  IDLen, DataLen;

	printf("[%d] <- %s\n", (int)S, Packet);

	if (packet_decode(Packet, ID, IDLen, Data, DataLen) < 0)
	{
		send_error(S, "Bad packet");
		return true;
	}

	if      (strcmp(ID, "CHAT")  == 0) handle_chat(S, Data);
	else if (strcmp(ID, "WHISP") == 0) handle_whisper(S, Data);
	else if (strcmp(ID, "LIST")  == 0) handle_list(S);
	else if (strcmp(ID, "HELP")  == 0) handle_help(S);
	else if (strcmp(ID, "JOIN") == 0) handle_join(S, Data);
	else if (strcmp(ID, "ROOMS") == 0) handle_rooms(S);
	else if (strcmp(ID, "SETPASS") == 0) handle_setpass(S, Data);
	else if (strcmp(ID, "KICK") == 0) handle_kick(S, Data);
	else if (strcmp(ID, "UNKICK") == 0) handle_unkick(S, Data);
	else if (strcmp(ID, "QUIT")  == 0)
	{
		char Out[MAX_PACKET_SIZE];
		Out[0] = '\0';
		packet_add_data(Out, "RES", "SUCCESS");
		packet_send(S, "QUIT", Out);        // confirm to the quitter
		remove_client(S, Master);           // also sends LEFT to the others
		return false;
	}
	else send_error(S, "Unknown packet");

	return true;
}

// ------------------------------------------------------------------ main
int main(int argc, char** argv)
{
	int     Port = PORT_NUMBER;
	WSADATA WsaData;

	if (2 == argc) Port = atoi(argv[1]);
	printf("Using port number : [%d]\n", Port);

	if (WSAStartup(MAKEWORD(2, 2), &WsaData) != 0)
	{
		printf("WSAStartup() error!\n");
		return 1;
	}

	SOCKET ServerSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (INVALID_SOCKET == ServerSocket)
	{
		printf("socket() error: %d\n", WSAGetLastError());
		WSACleanup();
		return 1;
	}

	SOCKADDR_IN ServerAddr = {};
	ServerAddr.sin_family      = AF_INET;
	ServerAddr.sin_port        = htons((u_short)Port);
	ServerAddr.sin_addr.s_addr = htonl(INADDR_ANY);

	if (SOCKET_ERROR == bind(ServerSocket, (SOCKADDR*)&ServerAddr, sizeof(ServerAddr)))
	{
		printf("bind() error: %d\n", WSAGetLastError());
		closesocket(ServerSocket);
		WSACleanup();
		return 1;
	}
	if (SOCKET_ERROR == listen(ServerSocket, SOMAXCONN))
	{
		printf("listen() error: %d\n", WSAGetLastError());
		closesocket(ServerSocket);
		WSACleanup();
		return 1;
	}

	fd_set ReadFds, TempFds;
	FD_ZERO(&ReadFds);
	FD_SET(ServerSocket, &ReadFds);
	printf("Server is running. Waiting for clients...\n");

	while (true)
	{
		TempFds = ReadFds;
		int Ready = select(0, &TempFds, NULL, NULL, NULL);
		if (SOCKET_ERROR == Ready)
		{
			printf("select() error: %d\n", WSAGetLastError());
			break;
		}

		for (u_int i = 0; i < TempFds.fd_count; i++)
		{
			SOCKET Sock = TempFds.fd_array[i];

			if (Sock == ServerSocket)
			{   // new connection
				SOCKADDR_IN ClientAddr;
				int ClientLen = sizeof(ClientAddr);
				SOCKET C = accept(ServerSocket, (SOCKADDR*)&ClientAddr, &ClientLen);
				if (INVALID_SOCKET == C)
				{
					printf("accept() error: %d\n", WSAGetLastError());
					continue;
				}
				if (ReadFds.fd_count >= FD_SETSIZE)
				{   // fd_set is full: refuse politely
					printf("Server full, refusing a connection.\n");
					closesocket(C);
					continue;
				}
				add_client(C, ReadFds);
			}
			else if (g_Clients.find(Sock) != g_Clients.end())
			{   // data from an existing client
				char Buf[RECV_SIZE];
				int  R = recv(Sock, Buf, RECV_SIZE, 0);
				if (R <= 0)
				{   // closed (0) or error (<0)
					remove_client(Sock, ReadFds);
					continue;
				}

				std::string& Stream = g_Clients[Sock];
				Stream.append(Buf, R);

				char Packet[MAX_PACKET_SIZE];
				while (packet_extract(Stream, Packet, MAX_PACKET_SIZE) > 0)
				{
					if (!handle_packet(Sock, Packet, ReadFds))
						break;              // client removed, stop using Stream
				}
			}
		}
	}

	closesocket(ServerSocket);
	WSACleanup();
	return 0;
}