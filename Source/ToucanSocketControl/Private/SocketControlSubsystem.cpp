#include "SocketControlSubsystem.h"

#include "Common/TcpSocketBuilder.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HttpPath.h"
#include "HttpServerModule.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "IHttpRouter.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "Interfaces/IPluginManager.h"
#include "Dom/JsonObject.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

DEFINE_LOG_CATEGORY_STATIC(LogToucanSocketControl, Log, All);

namespace
{
constexpr int32 WebSocketReceiveBufferSize = 8192;

FString MakeDeviceId()
{
	return FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
}

FString Sha1Base64(const FString& Value)
{
	FTCHARToUTF8 Utf8Value(*Value);
	FSHA1 Sha1;
	Sha1.Update(reinterpret_cast<const uint8*>(Utf8Value.Get()), Utf8Value.Length());
	Sha1.Final();

	uint8 Hash[20];
	Sha1.GetHash(Hash);
	return FBase64::Encode(Hash, UE_ARRAY_COUNT(Hash));
}

bool ReadLineFromBytes(const TArray<uint8>& Bytes, int32& Offset, FString& OutLine)
{
	int32 LineEnd = INDEX_NONE;
	for (int32 Index = Offset; Index + 1 < Bytes.Num(); ++Index)
	{
		if (Bytes[Index] == '\r' && Bytes[Index + 1] == '\n')
		{
			LineEnd = Index;
			break;
		}
	}

	if (LineEnd == INDEX_NONE)
	{
		return false;
	}

	const int32 LineLength = LineEnd - Offset;
	OutLine = FString(LineLength, reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Offset));
	Offset = LineEnd + 2;
	return true;
}
}

class USocketControlSubsystem::FWebSocketClientRunnable : public FRunnable, public TSharedFromThis<FWebSocketClientRunnable, ESPMode::ThreadSafe>
{
public:
	FWebSocketClientRunnable(USocketControlSubsystem* InOwner, FSocket* InSocket, const FString& InDeviceId, const FString& InAddress)
		: Owner(InOwner)
		, Socket(InSocket)
		, DeviceId(InDeviceId)
		, Address(InAddress)
	{
	}

	~FWebSocketClientRunnable()
	{
		Stop();
		if (Thread)
		{
			Thread->WaitForCompletion();
			delete Thread;
			Thread = nullptr;
		}
		CloseSocket();
	}

	void Start()
	{
		Thread = FRunnableThread::Create(this, *FString::Printf(TEXT("ToucanSocketClient_%s"), *DeviceId));
	}

	virtual uint32 Run() override
	{
		if (!PerformHandshake())
		{
			return 0;
		}

		AsyncTask(ENamedThreads::GameThread, [OwnerWeak = TWeakObjectPtr<USocketControlSubsystem>(Owner), DeviceId = DeviceId, Address = Address]()
		{
			if (USocketControlSubsystem* PinnedOwner = OwnerWeak.Get())
			{
				PinnedOwner->RegisterClient(DeviceId, Address);
			}
		});

		while (!bStopping)
		{
			FString Message;
			if (!ReadFrame(Message))
			{
				break;
			}

			AsyncTask(ENamedThreads::GameThread, [OwnerWeak = TWeakObjectPtr<USocketControlSubsystem>(Owner), DeviceId = DeviceId, Message = MoveTemp(Message)]()
			{
				if (USocketControlSubsystem* PinnedOwner = OwnerWeak.Get())
				{
					PinnedOwner->HandleClientJsonMessage(DeviceId, Message);
				}
			});
		}

		AsyncTask(ENamedThreads::GameThread, [OwnerWeak = TWeakObjectPtr<USocketControlSubsystem>(Owner), DeviceId = DeviceId]()
		{
			if (USocketControlSubsystem* PinnedOwner = OwnerWeak.Get())
			{
				PinnedOwner->UnregisterClient(DeviceId);
			}
		});

		return 0;
	}

	virtual void Stop() override
	{
		bStopping = true;
		CloseSocket();
	}

private:
	bool ReceiveBytes(TArray<uint8>& OutBytes, int32 TargetBytes)
	{
		OutBytes.Reset(TargetBytes);
		OutBytes.SetNumUninitialized(TargetBytes);

		int32 TotalRead = 0;
		while (!bStopping && TotalRead < TargetBytes)
		{
			int32 BytesRead = 0;
			if (!Socket || !Socket->Recv(OutBytes.GetData() + TotalRead, TargetBytes - TotalRead, BytesRead))
			{
				return false;
			}
			TotalRead += BytesRead;
		}

		return TotalRead == TargetBytes;
	}

	bool PerformHandshake()
	{
		TArray<uint8> RequestBytes;
		RequestBytes.Reserve(WebSocketReceiveBufferSize);

		while (!bStopping && RequestBytes.Num() < WebSocketReceiveBufferSize)
		{
			uint8 Byte = 0;
			int32 BytesRead = 0;
			if (!Socket || !Socket->Recv(&Byte, 1, BytesRead))
			{
				return false;
			}

			RequestBytes.Add(Byte);
			const int32 Count = RequestBytes.Num();
			if (Count >= 4 && RequestBytes[Count - 4] == '\r' && RequestBytes[Count - 3] == '\n' && RequestBytes[Count - 2] == '\r' && RequestBytes[Count - 1] == '\n')
			{
				break;
			}
		}

		int32 Offset = 0;
		FString Line;
		if (!ReadLineFromBytes(RequestBytes, Offset, Line) || !Line.StartsWith(TEXT("GET ")))
		{
			return false;
		}

		FString WebSocketKey;
		while (ReadLineFromBytes(RequestBytes, Offset, Line) && !Line.IsEmpty())
		{
			FString HeaderName;
			FString HeaderValue;
			if (Line.Split(TEXT(":"), &HeaderName, &HeaderValue))
			{
				if (HeaderName.TrimStartAndEnd().Equals(TEXT("Sec-WebSocket-Key"), ESearchCase::IgnoreCase))
				{
					WebSocketKey = HeaderValue.TrimStartAndEnd();
				}
			}
		}

		if (WebSocketKey.IsEmpty())
		{
			return false;
		}

		const FString AcceptKey = Sha1Base64(WebSocketKey + TEXT("258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
		const FString Response = FString::Printf(
			TEXT("HTTP/1.1 101 Switching Protocols\r\n")
			TEXT("Upgrade: websocket\r\n")
			TEXT("Connection: Upgrade\r\n")
			TEXT("Sec-WebSocket-Accept: %s\r\n\r\n"),
			*AcceptKey);

		FTCHARToUTF8 Utf8Response(*Response);
		int32 BytesSent = 0;
		return Socket && Socket->Send(reinterpret_cast<const uint8*>(Utf8Response.Get()), Utf8Response.Length(), BytesSent) && BytesSent == Utf8Response.Length();
	}

	bool ReadFrame(FString& OutMessage)
	{
		TArray<uint8> Header;
		if (!ReceiveBytes(Header, 2))
		{
			return false;
		}

		const uint8 OpCode = Header[0] & 0x0F;
		const bool bMasked = (Header[1] & 0x80) != 0;
		uint64 PayloadLength = Header[1] & 0x7F;

		if (OpCode == 0x8)
		{
			return false;
		}

		if (PayloadLength == 126)
		{
			TArray<uint8> ExtendedLength;
			if (!ReceiveBytes(ExtendedLength, 2))
			{
				return false;
			}
			PayloadLength = (static_cast<uint64>(ExtendedLength[0]) << 8) | ExtendedLength[1];
		}
		else if (PayloadLength == 127)
		{
			TArray<uint8> ExtendedLength;
			if (!ReceiveBytes(ExtendedLength, 8))
			{
				return false;
			}
			PayloadLength = 0;
			for (uint8 Byte : ExtendedLength)
			{
				PayloadLength = (PayloadLength << 8) | Byte;
			}
		}

		if (!bMasked || PayloadLength > 1024 * 1024)
		{
			return false;
		}

		TArray<uint8> Mask;
		if (!ReceiveBytes(Mask, 4))
		{
			return false;
		}

		TArray<uint8> Payload;
		if (!ReceiveBytes(Payload, static_cast<int32>(PayloadLength)))
		{
			return false;
		}

		for (int32 Index = 0; Index < Payload.Num(); ++Index)
		{
			Payload[Index] ^= Mask[Index % 4];
		}

		if (OpCode != 0x1)
		{
			return true;
		}

		FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Payload.GetData()), Payload.Num());
		OutMessage = FString(Converted.Length(), Converted.Get());
		return true;
	}

	void CloseSocket()
	{
		if (Socket)
		{
			Socket->Close();
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
			Socket = nullptr;
		}
	}

	USocketControlSubsystem* Owner = nullptr;
	FSocket* Socket = nullptr;
	FString DeviceId;
	FString Address;
	FRunnableThread* Thread = nullptr;
	FThreadSafeBool bStopping = false;
};

class USocketControlSubsystem::FWebSocketListenRunnable : public FRunnable, public TSharedFromThis<FWebSocketListenRunnable, ESPMode::ThreadSafe>
{
public:
	FWebSocketListenRunnable(USocketControlSubsystem* InOwner, int32 InPort)
		: Owner(InOwner)
		, Port(InPort)
	{
	}

	~FWebSocketListenRunnable()
	{
		Stop();
		if (Thread)
		{
			Thread->WaitForCompletion();
			delete Thread;
			Thread = nullptr;
		}
		CloseListenSocket();
	}

	bool Start()
	{
		ListenSocket = FTcpSocketBuilder(TEXT("ToucanSocketControlWebSocket"))
			.AsReusable()
			.BoundToPort(Port)
			.Listening(8);

		if (!ListenSocket)
		{
			UE_LOG(LogToucanSocketControl, Error, TEXT("Failed to start WebSocket listener on port %d."), Port);
			return false;
		}

		ListenSocket->SetNonBlocking(true);
		Thread = FRunnableThread::Create(this, TEXT("ToucanSocketControlWebSocketListen"));
		return Thread != nullptr;
	}

	virtual uint32 Run() override
	{
		while (!bStopping)
		{
			bool bHasPendingConnection = false;
			if (ListenSocket && ListenSocket->HasPendingConnection(bHasPendingConnection) && bHasPendingConnection)
			{
				TSharedRef<FInternetAddr> RemoteAddress = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
				FSocket* ClientSocket = ListenSocket->Accept(*RemoteAddress, TEXT("ToucanSocketControlWebSocketClient"));
				if (ClientSocket)
				{
					ClientSocket->SetNonBlocking(false);
					ClientSocket->SetNoDelay(true);

					const FString DeviceId = MakeDeviceId();
					const FString Address = RemoteAddress->ToString(true);
					TSharedPtr<FWebSocketClientRunnable, ESPMode::ThreadSafe> Client = MakeShared<FWebSocketClientRunnable, ESPMode::ThreadSafe>(Owner, ClientSocket, DeviceId, Address);
					Client->Start();

					AsyncTask(ENamedThreads::GameThread, [OwnerWeak = TWeakObjectPtr<USocketControlSubsystem>(Owner), Client]()
					{
						if (USocketControlSubsystem* PinnedOwner = OwnerWeak.Get())
						{
							FScopeLock Lock(&PinnedOwner->StateCriticalSection);
							PinnedOwner->ActiveWebSocketClients.Add(Client);
						}
					});
				}
			}

			FPlatformProcess::Sleep(0.01f);
		}

		return 0;
	}

	virtual void Stop() override
	{
		bStopping = true;
		CloseListenSocket();
	}

private:
	void CloseListenSocket()
	{
		if (ListenSocket)
		{
			ListenSocket->Close();
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(ListenSocket);
			ListenSocket = nullptr;
		}
	}

	USocketControlSubsystem* Owner = nullptr;
	int32 Port = 0;
	FSocket* ListenSocket = nullptr;
	FRunnableThread* Thread = nullptr;
	FThreadSafeBool bStopping = false;
};

void USocketControlSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UE_LOG(LogToucanSocketControl, Log, TEXT("Socket control subsystem initialized."));
}

void USocketControlSubsystem::Deinitialize()
{
	UE_LOG(LogToucanSocketControl, Log, TEXT("Socket control subsystem deinitializing."));
	Shutdown();
	Super::Deinitialize();
}

bool USocketControlSubsystem::BindHtmlToLocalAddress(const FString& Route, const FString& FilePath)
{
	const FString NormalizedRoute = NormalizeRoute(Route);
	const FString ResolvedPath = ResolveHtmlFilePath(FilePath);

	if (NormalizedRoute.IsEmpty() || ResolvedPath.IsEmpty())
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Failed to bind HTML. Route='%s' FilePath='%s' ResolvedPath='%s'."), *Route, *FilePath, *ResolvedPath);
		return false;
	}

	{
		FScopeLock Lock(&StateCriticalSection);
		HtmlRouteBindings.Add(NormalizedRoute, ResolvedPath);
	}

	UE_LOG(LogToucanSocketControl, Log, TEXT("Bound HTTP route '%s' to '%s'."), *NormalizedRoute, *ResolvedPath);
	return bHttpRunning ? RebuildHttpRoutes() : true;
}

bool USocketControlSubsystem::BindExampleHtmlToRoot()
{
	return BindHtmlToLocalAddress(TEXT("/"), TEXT("html/main.html"));
}

bool USocketControlSubsystem::BindFormPostRoute(const FString& Route, const FString& RedirectRoute)
{
	const FString NormalizedRoute = NormalizeRoute(Route);
	if (NormalizedRoute.IsEmpty() || NormalizedRoute == TEXT("/"))
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Invalid form POST route '%s'."), *Route);
		return false;
	}

	const FString NormalizedRedirectRoute = RedirectRoute.TrimStartAndEnd().IsEmpty()
		? FString()
		: NormalizeRoute(RedirectRoute);

	{
		FScopeLock Lock(&StateCriticalSection);
		FormPostRouteBindings.Add(NormalizedRoute, NormalizedRedirectRoute);
	}

	UE_LOG(LogToucanSocketControl, Log, TEXT("Bound form POST route '%s' with redirect '%s'."),
		*NormalizedRoute,
		NormalizedRedirectRoute.IsEmpty() ? TEXT("<none>") : *NormalizedRedirectRoute);
	return bHttpRunning ? RebuildHttpRoutes() : true;
}

bool USocketControlSubsystem::StartHttp(int32 Port)
{
	if (Port <= 0 || Port > 65535)
	{
		UE_LOG(LogToucanSocketControl, Warning, TEXT("Invalid HTTP port %d."), Port);
		return false;
	}

	LastHttpPort = Port;

	HttpRouter = FHttpServerModule::Get().GetHttpRouter(static_cast<uint32>(Port), true);
	if (!HttpRouter.IsValid())
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Could not create HTTP router for port %d."), Port);
		return false;
	}

	if (!RebuildHttpRoutes())
	{
		return false;
	}

	FHttpServerModule::Get().StartAllListeners();
	bHttpRunning = true;
	const FString LocalHttpUrl = GetLocalHttpUrl();
	UE_LOG(LogToucanSocketControl, Log, TEXT("HTTP server listening at %s."), *LocalHttpUrl);
	OnBoundToAddress.Broadcast(LocalHttpUrl);
	return true;
}

bool USocketControlSubsystem::StartListenWebSocket(int32 Port)
{
	if (Port <= 0 || Port > 65535)
	{
		UE_LOG(LogToucanSocketControl, Warning, TEXT("Invalid WebSocket port %d."), Port);
		return false;
	}

	LastWebSocketPort = Port;

	if (WebSocketListener.IsValid())
	{
		WebSocketListener->Stop();
		WebSocketListener.Reset();
	}

	WebSocketListener = MakeShared<FWebSocketListenRunnable, ESPMode::ThreadSafe>(this, Port);
	return WebSocketListener->Start();
}

TArray<FString> USocketControlSubsystem::GetConnectedDevicesInfo() const
{
	TArray<FString> Result;
	FScopeLock Lock(&StateCriticalSection);

	for (const TPair<FString, FConnectedDevice>& Pair : ConnectedDevices)
	{
		const FConnectedDevice& Device = Pair.Value;
		Result.Add(FString::Printf(TEXT("%s | %s | connected=%s | lastMessage=%s"),
			*Device.DeviceId,
			*Device.Address,
			*Device.ConnectedAtUtc.ToIso8601(),
			*Device.LastMessageAtUtc.ToIso8601()));
	}

	return Result;
}

FString USocketControlSubsystem::GetLocalHttpUrl() const
{
	return LastHttpPort > 0 ? FString::Printf(TEXT("http://%s:%d/"), *GetBestLocalIpAddress(), LastHttpPort) : FString();
}

void USocketControlSubsystem::Shutdown()
{
	if (WebSocketListener.IsValid())
	{
		WebSocketListener->Stop();
		WebSocketListener.Reset();
	}

	TArray<TSharedPtr<FWebSocketClientRunnable, ESPMode::ThreadSafe>> ClientsToStop;
	{
		FScopeLock Lock(&StateCriticalSection);
		ClientsToStop = ActiveWebSocketClients;
		ActiveWebSocketClients.Reset();
		ConnectedDevices.Reset();
	}

	for (const TSharedPtr<FWebSocketClientRunnable, ESPMode::ThreadSafe>& Client : ClientsToStop)
	{
		if (Client.IsValid())
		{
			Client->Stop();
		}
	}

	if (HttpRouter.IsValid())
	{
		for (const FHttpRouteHandle& RouteHandle : HttpRouteHandles)
		{
			HttpRouter->UnbindRoute(RouteHandle);
		}
		HttpRouteHandles.Reset();

		for (const FDelegateHandle& PreprocessorHandle : HttpPreprocessorHandles)
		{
			HttpRouter->UnregisterRequestPreprocessor(PreprocessorHandle);
		}
		HttpPreprocessorHandles.Reset();

		HttpRouter.Reset();
	}

	if (FHttpServerModule::IsAvailable())
	{
		FHttpServerModule::Get().StopAllListeners();
	}

	bHttpRunning = false;
}

bool USocketControlSubsystem::Restart()
{
	const int32 HttpPort = LastHttpPort;
	const int32 WebSocketPort = LastWebSocketPort;
	Shutdown();

	bool bStarted = true;
	if (HttpPort > 0)
	{
		bStarted &= StartHttp(HttpPort);
	}
	if (WebSocketPort > 0)
	{
		bStarted &= StartListenWebSocket(WebSocketPort);
	}

	return bStarted;
}

bool USocketControlSubsystem::RebuildHttpRoutes()
{
	if (!HttpRouter.IsValid())
	{
		return false;
	}

	for (const FHttpRouteHandle& RouteHandle : HttpRouteHandles)
	{
		HttpRouter->UnbindRoute(RouteHandle);
	}
	HttpRouteHandles.Reset();

	for (const FDelegateHandle& PreprocessorHandle : HttpPreprocessorHandles)
	{
		HttpRouter->UnregisterRequestPreprocessor(PreprocessorHandle);
	}
	HttpPreprocessorHandles.Reset();

	TMap<FString, FString> BindingsCopy;
	TMap<FString, FString> FormPostBindingsCopy;
	{
		FScopeLock Lock(&StateCriticalSection);
		BindingsCopy = HtmlRouteBindings;
		FormPostBindingsCopy = FormPostRouteBindings;
	}

	bool bAllBound = true;
	for (const TPair<FString, FString>& Binding : BindingsCopy)
	{
		bAllBound &= BindHttpRoute(Binding.Key, Binding.Value);
	}

	for (const TPair<FString, FString>& Binding : FormPostBindingsCopy)
	{
		bAllBound &= BindFormPostHttpRoute(Binding.Key, Binding.Value);
	}

	return bAllBound;
}

bool USocketControlSubsystem::BindHttpRoute(const FString& Route, const FString& FilePath)
{
	if (!HttpRouter.IsValid())
	{
		return false;
	}

	FHttpRequestHandler Handler = FHttpRequestHandler::CreateWeakLambda(this, [this, FilePath](const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
	{
		TArray<uint8> FileData;
		if (!FFileHelper::LoadFileToArray(FileData, *FilePath))
		{
			OnComplete(FHttpServerResponse::Error(EHttpServerResponseCodes::NotFound, TEXT("file_not_found"), FilePath));
			return true;
		}

		OnComplete(FHttpServerResponse::Create(MoveTemp(FileData), GetMimeTypeForFile(FilePath)));
		return true;
	});

	if (Route == TEXT("/"))
	{
		const FDelegateHandle PreprocessorHandle = HttpRouter->RegisterRequestPreprocessor(
			FHttpRequestHandler::CreateWeakLambda(this, [Handler](const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
			{
				if (Request.Verb == EHttpServerRequestVerbs::VERB_GET && Request.RelativePath.IsRoot())
				{
					return Handler.Execute(Request, OnComplete);
				}

				return false;
			}));

		if (!PreprocessorHandle.IsValid())
		{
			UE_LOG(LogToucanSocketControl, Error, TEXT("Failed to bind root HTTP route '%s' to '%s'."), *Route, *FilePath);
			return false;
		}

		HttpPreprocessorHandles.Add(PreprocessorHandle);
		return true;
	}

	const FHttpPath HttpPath(Route);
	if (!HttpPath.IsValidPath())
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Invalid HTTP route '%s'. Routes must start with '/' and cannot be the root path unless using '/' exactly."), *Route);
		return false;
	}

	const FHttpRouteHandle RouteHandle = HttpRouter->BindRoute(
		HttpPath,
		EHttpServerRequestVerbs::VERB_GET,
		Handler);

	if (!RouteHandle.IsValid())
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Failed to bind HTTP route '%s' to '%s'."), *Route, *FilePath);
		return false;
	}

	HttpRouteHandles.Add(RouteHandle);
	return true;
}

bool USocketControlSubsystem::BindFormPostHttpRoute(const FString& Route, const FString& RedirectRoute)
{
	if (!HttpRouter.IsValid())
	{
		return false;
	}

	const FHttpPath HttpPath(Route);
	if (!HttpPath.IsValidPath() || Route == TEXT("/"))
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Invalid form POST route '%s'."), *Route);
		return false;
	}

	const FHttpRouteHandle RouteHandle = HttpRouter->BindRoute(
		HttpPath,
		EHttpServerRequestVerbs::VERB_POST,
		FHttpRequestHandler::CreateWeakLambda(this, [this, Route, RedirectRoute](const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
		{
			const FUTF8ToTCHAR BodyText(reinterpret_cast<const ANSICHAR*>(Request.Body.GetData()), Request.Body.Num());
			const FString FormBody(BodyText.Length(), BodyText.Get());
			const FString JsonPayload = FormBodyToJson(FormBody);

			UE_LOG(LogToucanSocketControl, Log, TEXT("Form submitted to '%s': %s"), *Route, *JsonPayload);
			OnFormSubmitted.Broadcast(Route, JsonPayload);
			OnComplete(FHttpServerResponse::Create(BuildFormAcceptedPageHtml(Route, RedirectRoute), TEXT("text/html; charset=utf-8")));
			return true;
		}));

	if (!RouteHandle.IsValid())
	{
		UE_LOG(LogToucanSocketControl, Error, TEXT("Failed to bind form POST route '%s'."), *Route);
		return false;
	}

	HttpRouteHandles.Add(RouteHandle);
	return true;
}

FString USocketControlSubsystem::BuildFormAcceptedPageHtml(const FString& Route, const FString& RedirectRoute) const
{
	const FString EscapedRedirectRoute = HtmlEscape(RedirectRoute);
	const FString RedirectHeadHtml = RedirectRoute.IsEmpty()
		? FString()
		: FString::Printf(TEXT("<meta http-equiv=\"refresh\" content=\"0; url=%s\">"), *EscapedRedirectRoute);
	const FString RedirectBodyHtml = RedirectRoute.IsEmpty()
		? FString::Printf(TEXT("<p>The form was sent to %s.</p><form method=\"get\" action=\"/\"><button type=\"submit\">Back</button></form>"), *HtmlEscape(Route))
		: FString::Printf(TEXT("<p>The form was sent to %s.</p><p>Opening %s...</p><form method=\"get\" action=\"%s\"><button type=\"submit\">Continue</button></form><script>window.location.replace('%s');</script>"),
			*HtmlEscape(Route),
			*EscapedRedirectRoute,
			*EscapedRedirectRoute,
			*EscapedRedirectRoute);

	return FString::Printf(TEXT(R"HTML(<!doctype html>
<html lang="en">
<head>
	<meta charset="utf-8">
	<meta name="viewport" content="width=device-width, initial-scale=1">
	<title>Submitted</title>
	%s
	<style>
		:root {
			font-family: Arial, Helvetica, sans-serif;
			background: #f5f7fa;
			color: #172033;
		}
		body {
			min-height: 100vh;
			margin: 0;
			display: grid;
			place-items: center;
			background: #f5f7fa;
		}
		main {
			width: min(440px, calc(100vw - 32px));
			display: grid;
			gap: 18px;
		}
		h1 {
			margin: 0;
			font-size: 34px;
			line-height: 1.1;
		}
		p {
			margin: 0;
			font-size: 18px;
			line-height: 1.4;
		}
		button {
			min-height: 64px;
			border: 0;
			border-radius: 8px;
			background: #2563eb;
			color: #ffffff;
			font-size: 24px;
			font-weight: 700;
		}
	</style>
</head>
<body>
	<main>
		<h1>Submitted</h1>
		%s
	</main>
</body>
</html>)HTML"), *RedirectHeadHtml, *RedirectBodyHtml);
}

FString USocketControlSubsystem::HtmlEscape(const FString& Value) const
{
	FString Result = Value;
	Result.ReplaceInline(TEXT("&"), TEXT("&amp;"));
	Result.ReplaceInline(TEXT("<"), TEXT("&lt;"));
	Result.ReplaceInline(TEXT(">"), TEXT("&gt;"));
	Result.ReplaceInline(TEXT("\""), TEXT("&quot;"));
	Result.ReplaceInline(TEXT("'"), TEXT("&#39;"));
	return Result;
}

FString USocketControlSubsystem::UrlDecode(const FString& Value) const
{
	FString Result;
	for (int32 Index = 0; Index < Value.Len(); ++Index)
	{
		const TCHAR Character = Value[Index];
		if (Character == TEXT('+'))
		{
			Result.AppendChar(TEXT(' '));
		}
		else if (Character == TEXT('%') && Index + 2 < Value.Len())
		{
			const FString Hex = Value.Mid(Index + 1, 2);
			TCHAR* EndPointer = nullptr;
			const int32 Decoded = FCString::Strtoi(*Hex, &EndPointer, 16);
			if (EndPointer && *EndPointer == TEXT('\0'))
			{
				Result.AppendChar(static_cast<TCHAR>(Decoded));
				Index += 2;
			}
			else
			{
				Result.AppendChar(Character);
			}
		}
		else
		{
			Result.AppendChar(Character);
		}
	}
	return Result;
}

FString USocketControlSubsystem::FormBodyToJson(const FString& FormBody) const
{
	TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();

	TArray<FString> Pairs;
	FormBody.ParseIntoArray(Pairs, TEXT("&"), true);

	for (const FString& Pair : Pairs)
	{
		FString Key;
		FString Value;
		if (Pair.Split(TEXT("="), &Key, &Value))
		{
			JsonObject->SetStringField(UrlDecode(Key), UrlDecode(Value));
		}
	}

	FString JsonPayload;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonPayload);
	FJsonSerializer::Serialize(JsonObject, Writer);
	return JsonPayload;
}

FString USocketControlSubsystem::NormalizeRoute(const FString& Route) const
{
	FString Result = Route.TrimStartAndEnd();
	if (Result.IsEmpty())
	{
		Result = TEXT("/");
	}
	if (!Result.StartsWith(TEXT("/")))
	{
		Result = TEXT("/") + Result;
	}
	return Result;
}

FString USocketControlSubsystem::ResolveHtmlFilePath(const FString& FilePath) const
{
	FString ResolvedPath = FilePath.TrimStartAndEnd();
	FPaths::NormalizeFilename(ResolvedPath);

	if (FPaths::FileExists(ResolvedPath))
	{
		return FPaths::ConvertRelativePathToFull(ResolvedPath);
	}

	const FString ProjectRelative = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), FilePath);
	if (FPaths::FileExists(ProjectRelative))
	{
		return ProjectRelative;
	}

	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ToucanSocketControl")))
	{
		const FString PluginRelative = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir(), FilePath);
		if (FPaths::FileExists(PluginRelative))
		{
			return PluginRelative;
		}
	}

	const FString ProjectPluginRelative = FPaths::ConvertRelativePathToFull(FPaths::ProjectPluginsDir() / TEXT("ToucanSocketControl"), FilePath);
	if (FPaths::FileExists(ProjectPluginRelative))
	{
		return ProjectPluginRelative;
	}

	UE_LOG(LogToucanSocketControl, Error, TEXT("HTML file does not exist. Input='%s' Checked project='%s' Checked plugin='%s'."),
		*FilePath,
		*ProjectRelative,
		*ProjectPluginRelative);
	return FString();
}

FString USocketControlSubsystem::GetMimeTypeForFile(const FString& FilePath) const
{
	const FString Extension = FPaths::GetExtension(FilePath).ToLower();
	if (Extension == TEXT("html") || Extension == TEXT("htm"))
	{
		return TEXT("text/html; charset=utf-8");
	}
	if (Extension == TEXT("js"))
	{
		return TEXT("application/javascript; charset=utf-8");
	}
	if (Extension == TEXT("css"))
	{
		return TEXT("text/css; charset=utf-8");
	}
	if (Extension == TEXT("json"))
	{
		return TEXT("application/json; charset=utf-8");
	}
	if (Extension == TEXT("png"))
	{
		return TEXT("image/png");
	}
	if (Extension == TEXT("jpg") || Extension == TEXT("jpeg"))
	{
		return TEXT("image/jpeg");
	}
	if (Extension == TEXT("svg"))
	{
		return TEXT("image/svg+xml");
	}
	return TEXT("application/octet-stream");
}

FString USocketControlSubsystem::GetBestLocalIpAddress() const
{
	bool bCanBindAll = false;
	TSharedRef<FInternetAddr> LocalAddress = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLocalHostAddr(*GLog, bCanBindAll);
	if (LocalAddress->IsValid())
	{
		return LocalAddress->ToString(false);
	}
	return TEXT("127.0.0.1");
}

void USocketControlSubsystem::RegisterClient(const FString& DeviceId, const FString& Address)
{
	FConnectedDevice Device;
	Device.DeviceId = DeviceId;
	Device.Address = Address;
	Device.ConnectedAtUtc = FDateTime::UtcNow();
	Device.LastMessageAtUtc = Device.ConnectedAtUtc;

	{
		FScopeLock Lock(&StateCriticalSection);
		ConnectedDevices.Add(DeviceId, Device);
	}

	OnDeviceConnected.Broadcast(DeviceId, FString::Printf(TEXT("%s | %s"), *DeviceId, *Address));
}

void USocketControlSubsystem::UnregisterClient(const FString& DeviceId)
{
	FConnectedDevice RemovedDevice;
	bool bHadDevice = false;
	{
		FScopeLock Lock(&StateCriticalSection);
		bHadDevice = ConnectedDevices.RemoveAndCopyValue(DeviceId, RemovedDevice);
		ActiveWebSocketClients.RemoveAll([](const TSharedPtr<FWebSocketClientRunnable, ESPMode::ThreadSafe>& Client)
		{
			return !Client.IsValid();
		});
	}

	if (bHadDevice)
	{
		OnDeviceDisconnected.Broadcast(DeviceId, FString::Printf(TEXT("%s | %s"), *RemovedDevice.DeviceId, *RemovedDevice.Address));
	}
}

void USocketControlSubsystem::HandleClientJsonMessage(const FString& DeviceId, const FString& JsonPayload)
{
	{
		FScopeLock Lock(&StateCriticalSection);
		if (FConnectedDevice* Device = ConnectedDevices.Find(DeviceId))
		{
			Device->LastMessageAtUtc = FDateTime::UtcNow();
		}
	}

	FString LogMessage = JsonPayload;
	FString Command;
	TSharedPtr<FJsonObject> JsonObject;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonPayload);
	if (FJsonSerializer::Deserialize(Reader, JsonObject) && JsonObject.IsValid())
	{
		JsonObject->TryGetStringField(TEXT("message"), LogMessage);
		JsonObject->TryGetStringField(TEXT("command"), Command);
	}

	UE_LOG(LogToucanSocketControl, Log, TEXT("Socket control message from %s: %s"), *DeviceId, *LogMessage);
	if (!Command.IsEmpty())
	{
		OnCommandReceived.Broadcast(DeviceId, Command, JsonPayload);
	}

	if (Command == TEXT("triggerExampleEvent"))
	{
		UE_LOG(LogToucanSocketControl, Log, TEXT("Triggering example event from %s."), *DeviceId);
		OnExampleEventTriggered.Broadcast(DeviceId, JsonPayload);
	}

	OnJsonMessageReceived.Broadcast(DeviceId, JsonPayload);
}

bool USocketControlSubsystem::GetJsonStringField(const FString& JsonPayload, const FString& FieldName, FString& Value)
{
	Value.Empty();

	TSharedPtr<FJsonObject> JsonObject;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonPayload);

	if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
	{
		return false;
	}

	return JsonObject->TryGetStringField(FieldName, Value);
}

bool USocketControlSubsystem::GetCommand(const FString& JsonPayload, FString& Command)
{
	return GetJsonStringField(JsonPayload, TEXT("command"), Command);
}

bool USocketControlSubsystem::GetValue(const FString& JsonPayload, FString& Value)
{
	return GetJsonStringField(JsonPayload, TEXT("value"), Value);
}
