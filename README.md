# Toucan Socket Control

Runtime HTTP/WebSocket control server for tablet/browser interfaces.

## Actor Setup

Place `SocketControlServerActor` in a level and configure:

- `HtmlRoutes`: GET routes that serve HTML files, e.g. `/ -> html/setup.html`
- `FormPostRoutes`: POST routes that emit `OnFormSubmitted`, e.g. `/setup -> /control`
- `HttpPort`: default `8080`
- `WebSocketPort`: default `8081`

`OnBoundToAddress` fires after the HTTP server starts and returns the tablet URL.

Example setup:

```text
HtmlRoutes:
  /        -> html/setup.html
  /control -> Content/html/control.html

FormPostRoutes:
  /setup   -> /control
  /start   -> /control
```

## Lifetime

`SocketControlServerActor` starts/configures the shared `SocketControlSubsystem`.

The actor does **not** shut the server down on `EndPlay`. Call `ShutdownSocketControlServer()` explicitly if you want to stop it during gameplay.

The subsystem still shuts down automatically when the game instance deinitializes.
