
#include "ProcessClientMessage.h"
#include "../WydM/ClassSystem.h"
#include "../WydM/Utf8Name.h"

void Exec_MSG_CreateCharacter(int conn, char *pMsg)
{
	MSG_CreateCharacter *m = (MSG_CreateCharacter*)pMsg;

	wydm::Utf8SafeTruncateInPlace(m->MobName, NAME_LENGTH - 1);

	if(pUser[conn].Mode != USER_SELCHAR)
	{
		sprintf(temp, "err,createchar not user_selchar %d %d", conn, pUser[conn].Mode);
		Log(temp, pUser[conn].AccountName, pUser[conn].IP);
				
		SendClientSignal(conn, 0, _MSG_NewCharacterFail);
		return;
	} 

	if (!wydm::IsValidClass(m->MobClass))
	{
		sprintf(temp, "err,createchar invalid class %d %d", conn, m->MobClass);
		Log(temp, pUser[conn].AccountName, pUser[conn].IP);
		SendClientSignal(conn, 0, _MSG_NewCharacterFail);
		return;
	}

	if (BASE_CheckValidString(m->MobName))
	{
		m->Type = _MSG_DBCreateCharacter;
		m->ID = conn;

		pUser[conn].Mode = USER_WAITDB;

		DBServerSocket.SendOneMessage((char*)m, sizeof(MSG_CreateCharacter));

		sprintf(temp, "etc,createchar name:%s %d %d", m->MobName, conn, pUser[conn].Mode);
		Log(temp, pUser[conn].AccountName, pUser[conn].IP);
	}
	else
		SendClientSignal(conn, 0, _MSG_NewCharacterFail);
}