#include "SocketControlServerActor.h"

#include "Engine/GameInstance.h"
#include "SocketControlSubsystem.h"

ASocketControlServerActor::ASocketControlServerActor()
{
	PrimaryActorTick.bCanEverTick = false;

	HtmlRoutes.Add(FSocketControlHtmlRouteBinding());
}

void ASocketControlServerActor::BeginPlay()
{
	Super::BeginPlay();

	if (USocketControlSubsystem* SocketControlSubsystem = GetSocketControlSubsystem())
	{
		SocketControlSubsystem->OnCommandReceived.AddUniqueDynamic(this, &ASocketControlServerActor::HandleCommandReceived);
		SocketControlSubsystem->OnExampleEventTriggered.AddUniqueDynamic(this, &ASocketControlServerActor::HandleExampleEventTriggered);
		SocketControlSubsystem->OnFormSubmitted.AddUniqueDynamic(this, &ASocketControlServerActor::HandleFormSubmitted);
		SocketControlSubsystem->OnBoundToAddress.AddUniqueDynamic(this, &ASocketControlServerActor::HandleBoundToAddress);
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
		SocketControlSubsystem->OnCommandReceived.RemoveDynamic(this, &ASocketControlServerActor::HandleCommandReceived);
		SocketControlSubsystem->OnExampleEventTriggered.RemoveDynamic(this, &ASocketControlServerActor::HandleExampleEventTriggered);
		SocketControlSubsystem->OnFormSubmitted.RemoveDynamic(this, &ASocketControlServerActor::HandleFormSubmitted);
		SocketControlSubsystem->OnBoundToAddress.RemoveDynamic(this, &ASocketControlServerActor::HandleBoundToAddress);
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

	for (const FSocketControlHtmlRouteBinding& HtmlRoute : HtmlRoutes)
	{
		if (!SocketControlSubsystem->BindHtmlToLocalAddress(HtmlRoute.Route, HtmlRoute.HtmlFilePath))
		{
			UE_LOG(LogTemp, Error, TEXT("SocketControlServerActor failed to bind HTML route '%s' to '%s'."),
				*HtmlRoute.Route,
				*HtmlRoute.HtmlFilePath);
			return false;
		}
	}

	for (const FSocketControlFormPostRouteBinding& FormPostRoute : FormPostRoutes)
	{
		if (!SocketControlSubsystem->BindFormPostRoute(FormPostRoute.Route, FormPostRoute.RedirectRoute))
		{
			UE_LOG(LogTemp, Error, TEXT("SocketControlServerActor failed to bind form POST route '%s' with redirect '%s'."),
				*FormPostRoute.Route,
				*FormPostRoute.RedirectRoute);
			return false;
		}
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

void ASocketControlServerActor::HandleCommandReceived(const FString& DeviceId, const FString& Command, const FString& JsonPayload)
{
	OnCommandReceived.Broadcast(DeviceId, Command, JsonPayload);
}

void ASocketControlServerActor::HandleExampleEventTriggered(const FString& DeviceId, const FString& JsonPayload)
{
	OnExampleEventTriggered.Broadcast(DeviceId, JsonPayload);
}

void ASocketControlServerActor::HandleFormSubmitted(const FString& FormRoute, const FString& JsonPayload)
{
	OnFormSubmitted.Broadcast(FormRoute, JsonPayload);
}

void ASocketControlServerActor::HandleBoundToAddress(const FString& Url)
{
	OnBoundToAddress.Broadcast(Url);
}
