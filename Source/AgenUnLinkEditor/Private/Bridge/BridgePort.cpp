#include "Bridge/BridgePort.h"
#include "AgenUnLinkSettings.h"
#include "Bridge/BridgeServer.h"
#include "Bridge/BridgeSocket.h"

int32 AgenUnLink::ChooseBridgePort(int32 Wanted, TFunctionRef<bool(int32)> IsFree)
{
	const int32 Last = FMath::Min(Wanted + BridgePortSearchRange, 65535);
	for (int32 Port = Wanted; Port <= Last; ++Port)
	{
		if (IsFree(Port))
		{
			return Port;
		}
	}
	return Wanted;
}

bool AgenUnLink::IsLoopbackPortFree(int32 Port)
{
	FString Error;
	const TUniquePtr<IBridgeListener> Probe = ListenOnLoopback(Port, Error);
	if (!Probe.IsValid())
	{
		return false;
	}
	Probe->Close();
	return true;
}

bool AgenUnLink::RestartBridge()
{
	FAgenBridgeServer& Server = FAgenBridgeServer::Get();
	Server.Stop();
	return Server.Start(ChooseBridgePort(UAgenUnLinkSettings::Get()->BridgePort, [](int32 Port) { return IsLoopbackPortFree(Port); }));
}
