#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SocketControlSubsystem.h"
#include "SocketControlServerActor.generated.h"

USTRUCT(BlueprintType)
struct FSocketControlHtmlRouteBinding
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	FString Route = TEXT("/");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	FString HtmlFilePath = TEXT("html/main.html");
};

USTRUCT(BlueprintType)
struct FSocketControlFormPostRouteBinding
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	FString Route = TEXT("/setup");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	FString RedirectRoute = TEXT("/");
};

UCLASS(Blueprintable)
class TOUCANSOCKETCONTROL_API ASocketControlServerActor : public AActor
{
	GENERATED_BODY()

public:
	ASocketControlServerActor();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool StartSocketControlServer();

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	void ShutdownSocketControlServer();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	bool bAutoStart = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	TArray<FSocketControlHtmlRouteBinding> HtmlRoutes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	TArray<FSocketControlFormPostRouteBinding> FormPostRoutes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	int32 HttpPort = 8080;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	int32 WebSocketPort = 8081;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlCommandMessage OnCommandReceived;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlExampleEvent OnExampleEventTriggered;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlFormSubmitted OnFormSubmitted;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlBoundToAddress OnBoundToAddress;

private:
	USocketControlSubsystem* GetSocketControlSubsystem() const;

	UFUNCTION()
	void HandleCommandReceived(const FString& DeviceId, const FString& Command, const FString& JsonPayload);

	UFUNCTION()
	void HandleExampleEventTriggered(const FString& DeviceId, const FString& JsonPayload);

	UFUNCTION()
	void HandleFormSubmitted(const FString& FormRoute, const FString& JsonPayload);

	UFUNCTION()
	void HandleBoundToAddress(const FString& Url);

};
