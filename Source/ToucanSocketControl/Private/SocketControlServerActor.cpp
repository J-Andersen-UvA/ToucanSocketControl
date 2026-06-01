#include "SocketControlServerActor.h"

#include "Engine/GameInstance.h"
#include "SocketControlSubsystem.h"

ASocketControlServerActor::ASocketControlServerActor()
{
	PrimaryActorTick.bCanEverTick = false;
}

void ASocketControlServerActor::BeginPlay()
{
	Super::BeginPlay();

	if (USocketControlSubsystem* SocketControlSubsystem = GetSocketControlSubsystem())
	{
		SocketControlSubsystem->OnExampleEventTriggered.AddUniqueDynamic(this, &ASocketControlServerActor::HandleExampleEventTriggered);
	}

	if (bAutoStart)
	{
		StartSocketControlServer();
	}
}

void ASocketControlServerActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (USocketControlSubsystem* SocketControlSubsystem = GetSocketControlSubsystem())
	{
		SocketControlSubsystem->OnExampleEventTriggered.RemoveDynamic(this, &ASocketControlServerActor::HandleExampleEventTriggered);
	}

	ShutdownSocketControlServer();
	Super::EndPlay(EndPlayReason);
}

bool ASocketControlServerActor::StartSocketControlServer()
{
	USocketControlSubsystem* SocketControlSubsystem = GetSocketControlSubsystem();
	if (!SocketControlSubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("SocketControlServerActor could not find SocketControlSubsystem."));
		return false;
	}

	const bool bBoundHtml = bBindExampleHtmlToRoot
		? SocketControlSubsystem->BindExampleHtmlToRoot()
		: SocketControlSubsystem->BindHtmlToLocalAddress(Route, HtmlFilePath);

	if (!bBoundHtml)
	{
		UE_LOG(LogTemp, Error, TEXT("SocketControlServerActor failed to bind HTML route."));
		return false;
	}

	const bool bStartedHttp = SocketControlSubsystem->StartHttp(HttpPort);
	const bool bStartedWebSocket = SocketControlSubsystem->StartListenWebSocket(WebSocketPort);
	return bStartedHttp && bStartedWebSocket;
}

void ASocketControlServerActor::ShutdownSocketControlServer()
{
	if (USocketControlSubsystem* SocketControlSubsystem = GetSocketControlSubsystem())
	{
		SocketControlSubsystem->Shutdown();
	}
}

USocketControlSubsystem* ASocketControlServerActor::GetSocketControlSubsystem() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	return GameInstance ? GameInstance->GetSubsystem<USocketControlSubsystem>() : nullptr;
}

void ASocketControlServerActor::HandleExampleEventTriggered(const FString& DeviceId, const FString& JsonPayload)
{
	OnExampleEventTriggered.Broadcast(DeviceId, JsonPayload);
}
