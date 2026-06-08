#pragma once

#include "CoreMinimal.h"
#include "HttpRouteHandle.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SocketControlSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSocketControlJsonMessage, const FString&, DeviceId, const FString&, JsonPayload);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FSocketControlCommandMessage, const FString&, DeviceId, const FString&, Command, const FString&, JsonPayload);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSocketControlDeviceEvent, const FString&, DeviceId, const FString&, DeviceInfo);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSocketControlExampleEvent, const FString&, DeviceId, const FString&, JsonPayload);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSocketControlFormSubmitted, const FString&, Route, const FString&, JsonPayload);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSocketControlBoundToAddress, const FString&, Url);

UCLASS(BlueprintType)
class TOUCANSOCKETCONTROL_API USocketControlSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool BindHtmlToLocalAddress(const FString& Route, const FString& FilePath);

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool BindExampleHtmlToRoot();

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool BindFormPostRoute(const FString& Route, const FString& RedirectRoute);

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool StartHttp(int32 Port);

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool StartListenWebSocket(int32 Port);

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	TArray<FString> GetConnectedDevicesInfo() const;

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	FString GetLocalHttpUrl() const;

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	void Shutdown();

	UFUNCTION(BlueprintCallable, Category = "Socket Control")
	bool Restart();

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlJsonMessage OnJsonMessageReceived;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlCommandMessage OnCommandReceived;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlDeviceEvent OnDeviceConnected;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlDeviceEvent OnDeviceDisconnected;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlExampleEvent OnExampleEventTriggered;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlFormSubmitted OnFormSubmitted;

	UPROPERTY(BlueprintAssignable, Category = "Socket Control")
	FSocketControlBoundToAddress OnBoundToAddress;

	UFUNCTION(BlueprintPure, Category = "Socket Control|Json")
	static bool GetJsonStringField(const FString& JsonPayload, const FString& FieldName, FString& Value);

	UFUNCTION(BlueprintPure, Category = "Socket Control|Json")
	static bool GetCommand(const FString& JsonPayload, FString& Command);

	UFUNCTION(BlueprintPure, Category = "Socket Control|Json")
	static bool GetValue(const FString& JsonPayload, FString& Value);
private:
	struct FConnectedDevice
	{
		FString DeviceId;
		FString Address;
		FDateTime ConnectedAtUtc;
		FDateTime LastMessageAtUtc;
	};

	class FWebSocketClientRunnable;
	class FWebSocketListenRunnable;

	bool RebuildHttpRoutes();
	bool BindHttpRoute(const FString& Route, const FString& FilePath);
	bool BindFormPostHttpRoute(const FString& Route, const FString& RedirectRoute);
	FString BuildFormAcceptedPageHtml(const FString& Route, const FString& RedirectRoute) const;
	FString HtmlEscape(const FString& Value) const;
	FString UrlDecode(const FString& Value) const;
	FString FormBodyToJson(const FString& FormBody) const;
	FString NormalizeRoute(const FString& Route) const;
	FString ResolveHtmlFilePath(const FString& FilePath) const;
	FString GetMimeTypeForFile(const FString& FilePath) const;
	FString GetBestLocalIpAddress() const;

	void RegisterClient(const FString& DeviceId, const FString& Address);
	void UnregisterClient(const FString& DeviceId);
	void HandleClientJsonMessage(const FString& DeviceId, const FString& JsonPayload);

	mutable FCriticalSection StateCriticalSection;
	TMap<FString, FString> HtmlRouteBindings;
	TMap<FString, FString> FormPostRouteBindings;
	TMap<FString, FConnectedDevice> ConnectedDevices;
	TArray<TSharedPtr<FWebSocketClientRunnable, ESPMode::ThreadSafe>> ActiveWebSocketClients;

	TSharedPtr<class IHttpRouter> HttpRouter;
	TArray<FHttpRouteHandle> HttpRouteHandles;
	TArray<FDelegateHandle> HttpPreprocessorHandles;
	int32 LastHttpPort = 0;
	int32 LastWebSocketPort = 0;
	bool bHttpRunning = false;

	TSharedPtr<FWebSocketListenRunnable, ESPMode::ThreadSafe> WebSocketListener;
};
