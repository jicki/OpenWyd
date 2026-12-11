
#include "ProcessClientMessage.h"
#include "../WydM/SessionRegistry.h"

void Exec_MSG_CharacterLogout(int conn, char *pMsg)
{
	wydm::PlayerSessionRegistry::Default().ClearConn(conn);
	RemoveParty(conn);
	CharLogOut(conn);

	pUser[conn].cSock.SendMessageA();
}