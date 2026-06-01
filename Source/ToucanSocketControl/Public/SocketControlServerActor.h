#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SocketControlSubsystem.h"
#include "SocketControlServerActor.generated.h"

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
	bool bBindExampleHtmlToRoot = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control", meta = (EditCondition = "!bBindExampleHtmlToRoot"))
	FString Route = TEXT("/");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control", meta = (EditCondition = "!bBindExampleHtmlToRoot"))
	FString HtmlFilePath = TEXT("html/main.html");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	int32 HttpPort = 8080;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Socket Control")
	int32 WebSocketPort = 8081;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlExampleEvent OnExampleEventTriggered;

private:
	USocketControlSubsystem* GetSocketControlSubsystem() const;

	UFUNCTION()
	void HandleExampleEventTriggered(const FString& DeviceId, const FString& JsonPayload);
};
