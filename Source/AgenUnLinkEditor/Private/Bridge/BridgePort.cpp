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

FString AgenUnLink::BridgeBindFailureText(int32 Port, const FString& Reason, double FailingForSeconds)
{
	FString Text = FString::Printf(TEXT("Could not listen on 127.0.0.1:%d: %s. Is another editor using the port? Trying again every few seconds."), Port, *Reason);
	if (FailingForSeconds >= 60.0)
	{
		Text += FString::Printf(TEXT(" The port has been taken for a while, and until it is free the AI has no agen_* tools. \"netstat -ano | findstr :%d\" in a command prompt")
			TEXT(" shows the number of the program that holds it. If you need that program, choose another port in AgenUnLink, Settings, click \"Restart bridge\",")
			TEXT(" then restart the terminal session so that it uses the new port."), Port);
	}
	return Text;
}

bool AgenUnLink::RestartBridge()
{
	FAgenBridgeServer& Server = FAgenBridgeServer::Get();
	Server.Stop();
	return Server.Start(ChooseBridgePort(UAgenUnLinkSettings::Get()->BridgePort, [](int32 Port) { return IsLoopbackPortFree(Port); }));
}
