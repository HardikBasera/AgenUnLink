#include "Bridge/BridgePort.h"
#include "AgenLinkSettings.h"
#include "Bridge/BridgeServer.h"
#include "Bridge/BridgeSocket.h"

int32 AgenLink::ChooseBridgePort(int32 Wanted, TFunctionRef<bool(int32)> IsFree)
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

bool AgenLink::IsLoopbackPortFree(int32 Port)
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

bool AgenLink::RestartBridge()
{
	FAgenBridgeServer& Server = FAgenBridgeServer::Get();
	Server.Stop();
	return Server.Start(ChooseBridgePort(UAgenLinkSettings::Get()->BridgePort, [](int32 Port) { return IsLoopbackPortFree(Port); }));
}
