#include <winsock2.h>
#include <ws2tcpip.h>
#include <conio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sstream>


#pragma comment(lib, "Ws2_32.lib")

#define PORT_NUMBER 7890
#define IP_ADDRESS  "127.0.0.1"
#define MAX_PACKET_SIZE 1100
#define MAX_ID_SIZE     32
#define MAX_TEXT_LEN    500

static SOCKET      g_Sock = INVALID_SOCKET;
static std::string g_Input;              // what the user has typed so far
static std::string g_Stream;             // received bytes not yet a full packet
static int         g_MyID = -1;
static bool        g_Running = true;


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


// ------------------------------------------------------------ screen
static void show_prompt()
{
	printf("> %s", g_Input.c_str());
	fflush(stdout);
}

// Prints a message without wrecking the line the user is typing.
static void print_message(const std::string& Text)
{
	printf("\r%*s\r", (int)g_Input.size() + 2, "");   // wipe the prompt line
	printf("%s\n", Text.c_str());
	show_prompt();
}

static std::string get_text(const char* Data, const char* Name)
{
	char Buf[MAX_PACKET_SIZE];
	int  Size = sizeof(Buf);
	packet_parser_data(Data, Name, Buf, Size);
	return std::string(Buf, Size);
}

// ------------------------------------------------- packets from the server
static void handle_server_packet(const char* Packet)
{
	char ID[MAX_PACKET_SIZE], Data[MAX_PACKET_SIZE];
	int  IDLen, DataLen;
	if (packet_decode(Packet, ID, IDLen, Data, DataLen) < 0) return;

	std::string Line;

	if (strcmp(ID, "WELCOME") == 0)
	{
		g_MyID = packet_parser_data(Data, "ID");
		Line = "Welcome! Your ID is " + std::to_string(g_MyID) + "   (type /help for commands)";
	}
	else if (strcmp(ID, "ALREADY") == 0)
		Line = std::to_string(packet_parser_data(Data, "ID")) + " is already connected";
	else if (strcmp(ID, "NEWCON") == 0)
		Line = "New Connection! ID is " + std::to_string(packet_parser_data(Data, "ID"));
	else if (strcmp(ID, "LEFT") == 0)
		Line = "ID " + std::to_string(packet_parser_data(Data, "ID")) + " has left";
	else if (strcmp(ID, "CHAT") == 0)
	{
		int From = packet_parser_data(Data, "FROM");
		Line = "[" + std::to_string(From) + (From == g_MyID ? " (you)" : "") + "] " +
			get_text(Data, "TXT");
	}
	else if (strcmp(ID, "WHISPER") == 0)
		Line = "[Whisper from " + std::to_string(packet_parser_data(Data, "FROM")) + "] " +
		get_text(Data, "TXT");
	else if (strcmp(ID, "WHISPRES") == 0)
	{
		std::string To = std::to_string(packet_parser_data(Data, "TO"));
		if (get_text(Data, "RES") == "SUCCESS") Line = "Whisper sent to " + To;
		else Line = "Whisper to " + To + " failed: " + get_text(Data, "REASON");
	}
	else if (strcmp(ID, "LIST") == 0)
	{
		std::istringstream In(get_text(Data, "IDS"));
		std::string Tok;
		Line = "Connected users:";
		while (In >> Tok)
		{
			Line += " " + Tok;
			if (atoi(Tok.c_str()) == g_MyID) Line += "(you)";
		}
	}
	else if (strcmp(ID, "HELP") == 0)
		Line = get_text(Data, "TXT");
	else if (strcmp(ID, "QUIT") == 0)
	{
		Line = "You have left the chat. Bye!";
		g_Running = false;
	}
	else if (strcmp(ID, "JOINRES") == 0)
	{
		if (get_text(Data, "RES") == "SUCCESS")
		{
			Line = "You joined room: " + get_text(Data, "ROOM");
			if (packet_parser_data(Data, "MASTER") == 1)
				Line += "  (you are the room master)";
		}
		else Line = "Could not join: " + get_text(Data, "REASON");
	}
	else if (strcmp(ID, "SETPASSRES") == 0)
	{
		if (get_text(Data, "RES") == "SUCCESS")
			Line = "Room password is now " + get_text(Data, "STATE");
		else Line = "Could not set password: " + get_text(Data, "REASON");
	}
	else if (strcmp(ID, "MASTER") == 0)
	{
		int M = packet_parser_data(Data, "ID");
		Line = (M == g_MyID) ? "You are now the room master"
			: "ID " + std::to_string(M) + " is now the room master";
	}
	else if (strcmp(ID, "ROOMJOIN") == 0)
		Line = "ID " + std::to_string(packet_parser_data(Data, "ID")) + " joined this room";
	else if (strcmp(ID, "ROOMLEFT") == 0)
		Line = "ID " + std::to_string(packet_parser_data(Data, "ID")) + " left this room";
	else if (strcmp(ID, "ROOMS") == 0)
		Line = "Rooms: " + get_text(Data, "ROOMS");
	else if (strcmp(ID, "KICKED") == 0)
		Line = "You were kicked from room " + get_text(Data, "ROOM") + " by ID " +
		std::to_string(packet_parser_data(Data, "BY")) + ". You are back in the lobby.";
	else if (strcmp(ID, "KICKRES") == 0)
	{
		std::string Id = std::to_string(packet_parser_data(Data, "ID"));
		if (get_text(Data, "RES") == "SUCCESS") Line = "Kicked ID " + Id;
		else Line = "Could not kick: " + get_text(Data, "REASON");
	}
	else if (strcmp(ID, "UNKICKED") == 0)
		Line = "ID " + std::to_string(packet_parser_data(Data, "BY")) + " allowed you back into room " +
		get_text(Data, "ROOM") + ". Type /join " + get_text(Data, "ROOM") + " to return.";
	else if (strcmp(ID, "UNKICKRES") == 0)
	{
		std::string Id = std::to_string(packet_parser_data(Data, "ID"));
		if (get_text(Data, "RES") == "SUCCESS") Line = "ID " + Id + " may rejoin your room";
		else Line = "Could not unkick: " + get_text(Data, "REASON");
	}
	else if (strcmp(ID, "ERROR") == 0)
		Line = "Error: " + get_text(Data, "REASON");
	else
		return;   // unknown packet from server: ignore

	print_message(Line);
}

// ------------------------------------------------- user input -> packets
static void send_or_stop(const char* PacketID, const char* Data)
{
	if (!packet_send(g_Sock, PacketID, Data))
	{
		print_message("Send failed. Connection lost.");
		g_Running = false;
	}
}

static void handle_input_line(const std::string& Typed)
{
	// trim leading spaces
	size_t First = Typed.find_first_not_of(' ');
	if (First == std::string::npos) return;
	std::string Line = Typed.substr(First);

	char Out[MAX_PACKET_SIZE];
	Out[0] = '\0';

	if (Line[0] != '/')
	{   // normal chat text
		char Text[MAX_PACKET_SIZE];
		strcpy_s(Text, sizeof(Text), Line.c_str());
		packet_clean_text(Text);
		packet_add_data(Out, "TXT", Text);
		send_or_stop("CHAT", Out);
		return;
	}

	// split "/command rest"
	size_t Sp = Line.find(' ');
	std::string Cmd = Line.substr(0, Sp);
	std::string Rest = (Sp == std::string::npos) ? "" : Line.substr(Sp + 1);

	if (Cmd == "/whisper" || Cmd == "/w")
	{
		char* End = NULL;
		long  To = strtol(Rest.c_str(), &End, 10);
		std::string Msg = End ? End : "";
		size_t M = Msg.find_first_not_of(' ');
		if (End == Rest.c_str() || M == std::string::npos)
		{
			print_message("Usage: /whisper SessionID message");
			return;
		}
		char Text[MAX_PACKET_SIZE];
		strcpy_s(Text, sizeof(Text), Msg.c_str() + M);
		packet_clean_text(Text);
		packet_add_data(Out, "TO", (int)To);
		packet_add_data(Out, "TXT", Text);
		send_or_stop("WHISP", Out);
	}
	else if (Cmd == "/list" || Cmd == "/l") send_or_stop("LIST", "");
	else if (Cmd == "/quit" || Cmd == "/q") send_or_stop("QUIT", "");
	else if (Cmd == "/help" || Cmd == "/h") send_or_stop("HELP", "");
	else if (Cmd == "/rooms" || Cmd == "/r") send_or_stop("ROOMS", "");
	else if (Cmd == "/join" || Cmd == "/j") // join a room
	{
		// turns what the user typed into a room name, and sends it to the server
		std::istringstream In(Rest);
		std::string Name, Pass;
		In >> Name >> Pass;
		if (Name.empty()) { print_message("Usage: /join roomname [password]"); return; }

		char Text[MAX_PACKET_SIZE];
		strcpy_s(Text, sizeof(Text), Name.c_str());
		packet_clean_text(Text);
		packet_add_data(Out, "ROOM", Text);
		if (!Pass.empty())
		{
			strcpy_s(Text, sizeof(Text), Pass.c_str());
			packet_clean_text(Text);
			packet_add_data(Out, "PASS", Text);
		}
		send_or_stop("JOIN", Out);
	}
	else if (Cmd == "/pass") // set a room password
	{
		std::istringstream In(Rest);
		std::string Pass;
		In >> Pass;
		if (Pass.empty()) { print_message("Usage: /pass word   (or /pass off)"); return; }

		char Text[MAX_PACKET_SIZE];
		strcpy_s(Text, sizeof(Text), Pass.c_str());
		packet_clean_text(Text);
		packet_add_data(Out, "PASS", Text);
		send_or_stop("SETPASS", Out);
	}
	else if (Cmd == "/kick") // kick a user from the room
	{
		char* End = NULL;
		long  Id = strtol(Rest.c_str(), &End, 10);
		if (End == Rest.c_str()) { print_message("Usage: /kick SessionID"); return; }
		packet_add_data(Out, "ID", (int)Id);
		send_or_stop("KICK", Out);
	}
	else if (Cmd == "/unkick") // allow a user back into the room
	{
		char* End = NULL;
		long  Id = strtol(Rest.c_str(), &End, 10);
		if (End == Rest.c_str()) { print_message("Usage: /unkick SessionID"); return; }
		packet_add_data(Out, "ID", (int)Id);
		send_or_stop("UNKICK", Out);
	}
	else if (Cmd == "/lobby" || Cmd == "/leave")   // shortcut for /join lobby
	{
		packet_add_data(Out, "ROOM", "lobby");
		send_or_stop("JOIN", Out);
	}
	else print_message("Unknown command. Type /help");
}

// ------------------------------------------------------------------ main
int main(int argc, char** argv)
{
	const char* IPAddress = IP_ADDRESS;
	int         Port = PORT_NUMBER;
	if (argc >= 2) IPAddress = argv[1];
	if (argc >= 3) Port = atoi(argv[2]);

	WSADATA WsaData;
	if (WSAStartup(MAKEWORD(2, 2), &WsaData) != 0)
	{
		printf("WSAStartup() error!\n");
		return 1;
	}

	g_Sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (INVALID_SOCKET == g_Sock)
	{
		printf("socket() error: %d\n", WSAGetLastError());
		WSACleanup();
		return 1;
	}

	SOCKADDR_IN ServerAddr = {};
	ServerAddr.sin_family = AF_INET;
	ServerAddr.sin_port = htons((u_short)Port);
	if (inet_pton(AF_INET, IPAddress, &ServerAddr.sin_addr) != 1)
	{
		printf("Invalid IP address: %s\n", IPAddress);
		closesocket(g_Sock);
		WSACleanup();
		return 1;
	}

	printf("Connecting to %s:%d ...\n", IPAddress, Port);
	if (SOCKET_ERROR == connect(g_Sock, (SOCKADDR*)&ServerAddr, sizeof(ServerAddr)))
	{
		printf("Unable to connect to server: %d\n", WSAGetLastError());
		closesocket(g_Sock);
		WSACleanup();
		return 1;
	}
	printf("Connected.\n");
	show_prompt();

	while (g_Running)
	{
		if (_kbhit())
		{
			int Ch = _getch();
			if (Ch == 0 || Ch == 0xE0) { _getch(); continue; }   // arrow/function key: ignore

			if (Ch == '\r' || Ch == '\n')
			{
				putchar('\n');
				std::string Typed = g_Input;   // copy what was typed
				g_Input.clear();               // clear BEFORE processing
				handle_input_line(Typed);
				printf("\r  \r");
				if (g_Running) show_prompt();
			}
			else if (Ch == '\b')
			{
				if (!g_Input.empty()) { g_Input.pop_back(); printf("\b \b"); }
			}
			else if (Ch >= 32 && Ch < 127 && (int)g_Input.size() < MAX_TEXT_LEN)
			{
				g_Input.push_back((char)Ch);
				putchar(Ch);
			}
		}
		else
		{
			fd_set Fds;
			FD_ZERO(&Fds);
			FD_SET(g_Sock, &Fds);
			TIMEVAL Timeout;
			Timeout.tv_sec = 0;
			Timeout.tv_usec = 10000;       // 10 ms

			int Ready = select(0, &Fds, NULL, NULL, &Timeout);
			if (SOCKET_ERROR == Ready)
			{
				print_message("select() error.");
				break;
			}
			if (Ready > 0)
			{
				char Buf[1024];
				int  N = recv(g_Sock, Buf, sizeof(Buf), 0);
				if (N <= 0)
				{
					print_message("Connection to the server was closed.");
					break;
				}
				g_Stream.append(Buf, N);

				char Packet[MAX_PACKET_SIZE];
				while (packet_extract(g_Stream, Packet, MAX_PACKET_SIZE) > 0)
					handle_server_packet(Packet);
			}
		}
	}

	closesocket(g_Sock);
	WSACleanup();
	printf("\n");
	return 0;
}