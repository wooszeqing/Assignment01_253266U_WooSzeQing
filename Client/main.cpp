#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <string.h>

#pragma comment(lib, "Ws2_32.lib")

#define BUFLEN 1024
#define PORT   7890

int main(void)
{
    WSADATA     wsaData;
    SOCKET      ConnectSocket;
    sockaddr_in ServerAddr;
    char        Buffer[BUFLEN];
    int         Result;

    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
    {
        printf("WSAStartup failed\n");
        return 1;
    }

    ConnectSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ConnectSocket == INVALID_SOCKET)
    {
        printf("socket failed: %d\n", WSAGetLastError());
        WSACleanup();
        return 1;
    }

    ServerAddr.sin_family = AF_INET;
    ServerAddr.sin_port = htons(PORT);
    inet_pton(AF_INET, "127.0.0.1", &ServerAddr.sin_addr);

    if (connect(ConnectSocket, (SOCKADDR*)&ServerAddr, sizeof(ServerAddr)) == SOCKET_ERROR)
    {
        printf("connect failed: %d\n", WSAGetLastError());
        closesocket(ConnectSocket);
        WSACleanup();
        return 1;
    }
    printf("Connected to server.\n");

    while (1)
    {
        printf("Enter message: ");
        if (fgets(Buffer, BUFLEN, stdin) == NULL)
            break;
        Buffer[strcspn(Buffer, "\r\n")] = '\0';   // strip the newline
        if (Buffer[0] == '\0')
            continue;                             // ignore empty lines

        if (send(ConnectSocket, Buffer, (int)strlen(Buffer), 0) == SOCKET_ERROR)
        {
            printf("send failed: %d\n", WSAGetLastError());
            break;
        }

        memset(Buffer, 0, BUFLEN);
        Result = recv(ConnectSocket, Buffer, BUFLEN - 1, 0);
        if (Result > 0)
            printf("Echo from server: %s\n", Buffer);
        else
        {
            printf("Connection closed.\n");
            break;
        }
    }

    closesocket(ConnectSocket);
    WSACleanup();
    return 0;
}