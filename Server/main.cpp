#include <winsock2.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <map>
#include <set>
#include <string>

#pragma comment(lib, "Ws2_32.lib")

#define PORT_NUMBER 7890
#define RECV_SIZE   1024

// ===================== packet management (Lab 05) =====================
#define MAX_PACKET_SIZE 1100
#define MAX_ID_SIZE     32
#define MAX_TEXT_LEN    500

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
// ===================== end of packet management =====================

static std::map<SOCKET, std::string> g_Clients;             // session ID -> bytes not yet a packet
static std::map<SOCKET, std::string> g_Room;                // session ID -> room name
static std::map<std::string, SOCKET> g_RoomMaster;          // room -> master's session ID
static std::map<std::string, std::string> g_RoomPass;       // room -> password
static std::map<std::string, std::set<SOCKET>> g_RoomBan;   // room -> kicked session IDs

static const char HELP_TEXT[] =
	"Commands:\n"
	"  /h, /help             show this help\n"
	"  /l, /list             list connected IDs\n"
	"  /w, /whisper ID msg   private message\n"
	"  /j, /join NAME [PASS] join or create a room\n"
	"  /r, /rooms            list rooms and user counts\n"
	"  /lobby, /leave        back to the lobby\n"
	"  /pass WORD | off      (master) set or remove room password\n"
	"  /kick ID, /unkick ID  (master) remove a user / let them back\n"
	"  /q, /quit             leave the chat\n"
	"Any other text is sent to your room.";

// ------------------------------------------------------------- helpers
// Fills Out with "ID=n" and returns it.
static char* id_data(char Out[], int Id)
{
	Out[0] = '\0';
	packet_add_data(Out, "ID", Id);
	return Out;
}

// Fills Out with "RES=SUCCESS" or "RES=FAIL REASON=...".
static void add_result(char Out[], const char* Reason)
{
	Out[0] = '\0';
	packet_add_data(Out, "RES", Reason ? "FAIL" : "SUCCESS");
	if (Reason) packet_add_data(Out, "REASON", Reason);
}

static void broadcast(const char* PacketID, const char* Data, SOCKET Except = INVALID_SOCKET)
{
	for (auto& C : g_Clients)
		if (C.first != Except) packet_send(C.first, PacketID, Data);
}

static void broadcast_room(const char* PacketID, const char* Data,
	const std::string& Room, SOCKET Except = INVALID_SOCKET)
{
	for (auto& C : g_Clients)
		if (C.first != Except && g_Room[C.first] == Room) packet_send(C.first, PacketID, Data);
}

static bool room_has_members(const std::string& Room)
{
	for (auto& R : g_Room)
		if (R.second == Room) return true;
	return false;
}

// Call AFTER 'Left' is no longer in the room.
static void fix_master(const std::string& Room, SOCKET Left)
{
	auto M = g_RoomMaster.find(Room);
	if (M == g_RoomMaster.end() || M->second != Left) return;
	for (auto& C : g_Room)
		if (C.second == Room)
		{
			char Out[MAX_PACKET_SIZE];
			M->second = C.first;                          // next person becomes master
			broadcast_room("MASTER", id_data(Out, (int)C.first), Room);
			return;
		}
	g_RoomMaster.erase(M);                                // room is empty: forget it
	g_RoomPass.erase(Room);
	g_RoomBan.erase(Room);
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
	if (!g_Clients.count(S)) return;
	shutdown(S, SD_SEND);
	closesocket(S);
	FD_CLR(S, &Master);
	g_Clients.erase(S);
	std::string OldRoom = g_Room[S];
	g_Room.erase(S);
	fix_master(OldRoom, S);
	for (auto& B : g_RoomBan) B.second.erase(S);         // Windows reuses socket numbers
	printf("Client left: Session ID %d (%d connected)\n", (int)S, (int)g_Clients.size());

	char Out[MAX_PACKET_SIZE];
	broadcast("LEFT", id_data(Out, (int)S));
}

static void add_client(SOCKET C, fd_set& Master)
{
	FD_SET(C, &Master);
	g_Clients[C] = "";
	g_Room[C] = "lobby";
	printf("New client: Session ID %d (%d connected)\n", (int)C, (int)g_Clients.size());

	char Out[MAX_PACKET_SIZE];
	packet_send(C, "WELCOME", id_data(Out, (int)C));                  // 1. welcome
	for (auto& O : g_Clients)                                         // 2. who is here
		if (O.first != C) packet_send(C, "ALREADY", id_data(Out, (int)O.first));
	broadcast("NEWCON", id_data(Out, (int)C), C);                     // 3. tell the rest
}

// ------------------------------------------------------- packet handlers
static void handle_chat(SOCKET S, const char* Data)
{
	char Text[MAX_PACKET_SIZE], Out[MAX_PACKET_SIZE];
	int  Size = sizeof(Text);
	packet_parser_data(Data, "TXT", Text, Size);
	if (Size == 0) { send_error(S, "Empty message"); return; }
	packet_clean_text(Text);

	Out[0] = '\0';
	packet_add_data(Out, "FROM", (int)S);
	packet_add_data(Out, "TXT", Text);
	broadcast_room("CHAT", Out, g_Room[S]);              // everyone in the room, sender too
}

static void handle_whisper(SOCKET S, const char* Data)
{
	int  To = packet_parser_data(Data, "TO");
	char Text[MAX_PACKET_SIZE], Out[MAX_PACKET_SIZE];
	int  Size = sizeof(Text);
	packet_parser_data(Data, "TXT", Text, Size);

	const char* Reason = NULL;
	if (To <= 0 || Size == 0)              Reason = "Bad whisper format";
	else if (To == (int)S)                 Reason = "You cannot whisper to yourself";
	else if (!g_Clients.count((SOCKET)To)) Reason = "User not found";
	else
	{
		packet_clean_text(Text);
		Out[0] = '\0';
		packet_add_data(Out, "FROM", (int)S);
		packet_add_data(Out, "TXT", Text);
		if (!packet_send((SOCKET)To, "WHISPER", Out)) Reason = "Send failed";
	}
	add_result(Out, Reason);
	packet_add_data(Out, "TO", To);
	packet_send(S, "WHISPRES", Out);
}

static void handle_list(SOCKET S)
{
	std::string Ids;
	for (auto& C : g_Clients) Ids += (Ids.empty() ? "" : " ") + std::to_string((int)C.first);

	char Out[MAX_PACKET_SIZE];
	add_result(Out, NULL);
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

// Room names and passwords: 1-16 letters, digits or _
static bool valid_room_name(const char* Name)
{
	size_t Len = strlen(Name);
	if (Len == 0 || Len > 16) return false;
	for (size_t i = 0; i < Len; i++)
		if (!isalnum((unsigned char)Name[i]) && Name[i] != '_') return false;
	return true;
}

static void handle_join(SOCKET S, const char* Data)
{
	char Name[MAX_PACKET_SIZE], Pass[MAX_PACKET_SIZE], Out[MAX_PACKET_SIZE];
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
	if (!Reason)
	{
		bool        IsNew = !room_has_members(Name);
		std::string Old = g_Room[S];

		id_data(Out, (int)S);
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

	add_result(Out, Reason);
	if (!Reason)
	{
		packet_add_data(Out, "ROOM", Name);
		packet_add_data(Out, "MASTER", IsMaster ? 1 : 0);
	}
	packet_send(S, "JOINRES", Out);
}

static void handle_setpass(SOCKET S, const char* Data)
{
	std::string Room = g_Room[S];
	char Pass[MAX_PACKET_SIZE], Out[MAX_PACKET_SIZE];
	int  PassSize = sizeof(Pass);
	packet_parser_data(Data, "PASS", Pass, PassSize);
	bool Remove = (PassSize == 0 || strcmp(Pass, "off") == 0);

	const char* Reason = NULL;
	if (Room == "lobby")                        Reason = "The lobby has no room master";
	else if (g_RoomMaster[Room] != S)           Reason = "Only the room master can set a password";
	else if (!Remove && !valid_room_name(Pass)) Reason = "Password must be 1-16 letters, digits or _";
	else if (Remove)                            g_RoomPass.erase(Room);
	else                                        g_RoomPass[Room] = Pass;

	add_result(Out, Reason);
	if (!Reason) packet_add_data(Out, "STATE", Remove ? "OFF" : "ON");
	packet_send(S, "SETPASSRES", Out);
}

static void handle_kick(SOCKET S, const char* Data)
{
	int         Target = packet_parser_data(Data, "ID");
	SOCKET      T = (SOCKET)Target;
	std::string Room = g_Room[S];
	char        Out[MAX_PACKET_SIZE];

	const char* Reason = NULL;
	if (Room == "lobby")              Reason = "The lobby has no room master";
	else if (g_RoomMaster[Room] != S) Reason = "Only the room master can kick";
	else if (Target <= 0)             Reason = "Bad user ID";
	else if (Target == (int)S)        Reason = "You cannot kick yourself";
	else if (!g_Room.count(T))        Reason = "User not found";
	else if (g_Room[T] != Room)       Reason = "That user is not in your room";
	else
	{
		g_RoomBan[Room].insert(T);
		id_data(Out, Target);
		broadcast_room("ROOMLEFT", Out, Room, T);       // room hears them go
		g_Room[T] = "lobby";
		broadcast_room("ROOMJOIN", Out, "lobby", T);    // lobby hears them arrive

		Out[0] = '\0';
		packet_add_data(Out, "ROOM", Room.c_str());
		packet_add_data(Out, "BY", (int)S);
		packet_send(T, "KICKED", Out);                  // tell the victim
	}
	add_result(Out, Reason);
	packet_add_data(Out, "ID", Target);
	packet_send(S, "KICKRES", Out);                     // answer to the master
}

static void handle_unkick(SOCKET S, const char* Data)
{
	int         Target = packet_parser_data(Data, "ID");
	SOCKET      T = (SOCKET)Target;
	std::string Room = g_Room[S];
	char        Out[MAX_PACKET_SIZE];

	const char* Reason = NULL;
	if (Room == "lobby")              Reason = "The lobby has no room master";
	else if (g_RoomMaster[Room] != S) Reason = "Only the room master can unkick";
	else if (Target <= 0)             Reason = "Bad user ID";
	else if (!g_RoomBan.count(Room) || !g_RoomBan[Room].count(T))
		Reason = "That user is not banned from this room";
	else
	{
		g_RoomBan[Room].erase(T);
		if (g_Clients.count(T))
		{
			Out[0] = '\0';
			packet_add_data(Out, "ROOM", Room.c_str());
			packet_add_data(Out, "BY", (int)S);
			packet_send(T, "UNKICKED", Out);            // tell them they may rejoin
		}
	}
	add_result(Out, Reason);
	packet_add_data(Out, "ID", Target);
	packet_send(S, "UNKICKRES", Out);
}

static void handle_rooms(SOCKET S)
{
	std::map<std::string, int> Count;
	for (auto& R : g_Room) Count[R.second]++;

	std::string Txt;
	for (auto& R : Count)
		Txt += (Txt.empty() ? "" : " ") + R.first + "(" + std::to_string(R.second) + ")";

	char Out[MAX_PACKET_SIZE];
	add_result(Out, NULL);
	packet_add_data(Out, "ROOMS", Txt.c_str());
	packet_send(S, "ROOMS", Out);
}

// Returns false if the client was removed (so the caller stops using it).
static bool handle_packet(SOCKET S, const char* Packet, fd_set& Master)
{
	char ID[MAX_PACKET_SIZE], Data[MAX_PACKET_SIZE];
	int  IDLen, DataLen;

	printf("[%d] <- %s\n", (int)S, Packet);
	if (packet_decode(Packet, ID, IDLen, Data, DataLen) < 0) { send_error(S, "Bad packet"); return true; }

	if      (!strcmp(ID, "CHAT"))    handle_chat(S, Data);
	else if (!strcmp(ID, "WHISP"))   handle_whisper(S, Data);
	else if (!strcmp(ID, "LIST"))    handle_list(S);
	else if (!strcmp(ID, "HELP"))    handle_help(S);
	else if (!strcmp(ID, "JOIN"))    handle_join(S, Data);
	else if (!strcmp(ID, "ROOMS"))   handle_rooms(S);
	else if (!strcmp(ID, "SETPASS")) handle_setpass(S, Data);
	else if (!strcmp(ID, "KICK"))    handle_kick(S, Data);
	else if (!strcmp(ID, "UNKICK"))  handle_unkick(S, Data);
	else if (!strcmp(ID, "QUIT"))
	{
		char Out[MAX_PACKET_SIZE];
		add_result(Out, NULL);
		packet_send(S, "QUIT", Out);       // confirm to the quitter
		remove_client(S, Master);          // also sends LEFT to the others
		return false;
	}
	else send_error(S, "Unknown packet");
	return true;
}

// ------------------------------------------------------------------ main
static int fail(const char* What, SOCKET S)
{
	printf("%s error: %d\n", What, WSAGetLastError());
	closesocket(S);
	WSACleanup();
	return 1;
}

int main(int argc, char** argv)
{
	int     Port = (argc == 2) ? atoi(argv[1]) : PORT_NUMBER;
	WSADATA WsaData;
	printf("Using port number : [%d]\n", Port);

	if (WSAStartup(MAKEWORD(2, 2), &WsaData) != 0) { printf("WSAStartup() error!\n"); return 1; }

	SOCKET ServerSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (ServerSocket == INVALID_SOCKET)
	{
		printf("socket() error: %d\n", WSAGetLastError());
		WSACleanup();
		return 1;
	}

	SOCKADDR_IN ServerAddr = {};
	ServerAddr.sin_family      = AF_INET;
	ServerAddr.sin_port        = htons((u_short)Port);
	ServerAddr.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(ServerSocket, (SOCKADDR*)&ServerAddr, sizeof(ServerAddr)) == SOCKET_ERROR)
		return fail("bind()", ServerSocket);
	if (listen(ServerSocket, SOMAXCONN) == SOCKET_ERROR)
		return fail("listen()", ServerSocket);

	fd_set ReadFds, TempFds;
	FD_ZERO(&ReadFds);
	FD_SET(ServerSocket, &ReadFds);
	printf("Server is running. Waiting for clients...\n");

	while (true)
	{
		TempFds = ReadFds;
		if (select(0, &TempFds, NULL, NULL, NULL) == SOCKET_ERROR)
		{
			printf("select() error: %d\n", WSAGetLastError());
			break;
		}

		for (u_int i = 0; i < TempFds.fd_count; i++)
		{
			SOCKET Sock = TempFds.fd_array[i];
			if (Sock == ServerSocket)
			{   // new connection
				SOCKET C = accept(ServerSocket, NULL, NULL);
				if (C == INVALID_SOCKET) { printf("accept() error: %d\n", WSAGetLastError()); continue; }
				if (ReadFds.fd_count >= FD_SETSIZE)
				{   // fd_set is full: refuse politely
					printf("Server full, refusing a connection.\n");
					closesocket(C);
					continue;
				}
				add_client(C, ReadFds);
			}
			else if (g_Clients.count(Sock))
			{   // data from an existing client
				char Buf[RECV_SIZE];
				int  R = recv(Sock, Buf, RECV_SIZE, 0);
				if (R <= 0) { remove_client(Sock, ReadFds); continue; }   // closed or error

				std::string& Stream = g_Clients[Sock];
				Stream.append(Buf, R);
				char Packet[MAX_PACKET_SIZE];
				while (packet_extract(Stream, Packet, MAX_PACKET_SIZE) > 0)
					if (!handle_packet(Sock, Packet, ReadFds)) break;   // client removed
			}
		}
	}

	closesocket(ServerSocket);
	WSACleanup();
	return 0;
}
