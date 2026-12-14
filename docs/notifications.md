# Notification configuration

`notifications: true` and `notifications: false` still work. To customize
notifications, use an object instead. Omitted settings retain the current
behavior. Restart the resident after editing `config.json`.

The shipped `config.example.json` lists every event with its existing defaults,
and references `config.schema.json` for editor completion. Event timeouts are
omitted there intentionally so they keep inheriting the global/default timeout.

```json
{
  "notifications": {
    "enabled": true,
    "urgency": "normal",
    "replace": false,
    "content": {
      "path": false,
      "filename": true,
      "preview": false
    },
    "events": {
      "screenshotSaved": {
        "buttons": ["open", "folder"],
        "timeout": 3000
      },
      "recordingSaved": {
        "buttons": ["open", "folder", "edit"]
      },
      "screenshotCopied": { "enabled": false },
      "uploadProgress": { "buttons": ["cancel"] },
      "uploadSucceeded": {
        "buttons": ["open"],
        "content": { "url": false }
      },
      "uploadFailed": {
        "timeout": 8000,
        "urgency": "critical"
      },
      "qrSucceeded": { "buttons": [] },
      "ocrEmpty": { "enabled": false },
      "captureFailed": { "replace": true }
    }
  }
}
```

## Settings and inheritance

| Key | Meaning |
|---|---|
| `enabled` | Root: master on/off switch. Event: enable/disable that event. |
| `timeout` | Milliseconds; `-1` asks the notification server for its default, `0` requests persistence. |
| `urgency` | `"low"`, `"normal"` or `"critical"`. Default: `"normal"`. |
| `replace` | Replace the previous notification of the **same event**, rather than adding another. Default: `false`. |
| `content` | Object of visibility switches described below. |
| `events` | Object whose keys are the event names below. Root only. |
| `buttons` | Array of allowed button IDs for this event. Event only; `[]` means no buttons. |

Root settings supply defaults; event settings override them. The master switch
always wins: an enabled event cannot bypass `notifications.enabled: false`.
The CLI `--notifications` / `--no-notifications` switches override the master
for that request without discarding event policies.

The existing top-level `notificationTimeout` remains the fallback timeout.
Defaults remain 5000 ms for regular notifications and persistent upload progress.
An explicit root `timeout` also overrides progress. Upload failures always have
a finite timeout: their event timeout must be positive, and nonpositive inherited
timeouts fall back to 5000 ms.

Unknown keys/events, invalid types, duplicate buttons and inapplicable buttons
reject the configuration transactionally. Reading configuration or constructing
a notification never executes an action or uploads a file.

## Events and buttons

All events are enabled by default, but are emitted only when the corresponding
event actually occurs.

| Event | Trigger | Available/default button IDs |
|---|---|---|
| `screenshotSaved` | Screenshot saved, including save-with-copy results | `open`, `folder`, `edit`, `upload` |
| `recordingSaved` | Recording saved normally | `open`, `folder`, `edit`, `upload` |
| `recordingStopped` | A usable recording saved after an unexpected stop/source loss; replaces `recordingSaved` for that result | `open`, `folder`, `edit`, `upload` |
| `screenshotCopied` | Copy-only screenshot succeeded | None |
| `uploadProgress` | Upload started, including an upload for Lens | `cancel` |
| `uploadSucceeded` | Upload completed, including Lens | `open` |
| `uploadFailed` | Upload failed or could not start | None |
| `uploadCancelled` | Upload cancelled | None |
| `qrSucceeded` | QR/barcode result successfully copied | `open` for a valid HTTP(S) result only |
| `qrEmpty` | No QR/barcode found | None |
| `qrFailed` | QR recognition or copying failed | None |
| `ocrSucceeded` | Recognized text successfully copied | None |
| `ocrEmpty` | No text found | None |
| `ocrFailed` | OCR or copying failed | None |
| `captureFailed` | Screenshot capture/save failed | None |
| `recordingFailed` | Recording failed without a usable published result | None |
| `operationFailed` | Other failures, such as editor/browser handoff | None |

Buttons appear only when applicable: Edit needs a configured editor, Upload
needs an available destination and no upload in progress, and URL Open needs a
valid HTTP(S) URL. Button filtering is also enforced when processing action
signals, not just when drawing the notification.

Existing suppression rules remain: direct Open, Open Folder, Edit, Upload and
Lens actions do not additionally emit a saved-file notification. Lens still
opens automatically after its explicit upload succeeds, regardless of whether
its completion notification/Open button is disabled. Lens is never a notification
button, and upload completion offers **Open only**, not editor/file/upload actions.
QR URLs never open automatically. Disabling QR/OCR notifications does not
disable recognition or automatic clipboard copying.

## Content visibility

`content` can appear at the root or inside an event. All values are booleans.

| Key | Default | Controls |
|---|---|---|
| `path` | `true` | Directory component of a saved file's displayed path |
| `filename` | `true` | Filename component, and filenames shown during upload progress |
| `uploader` | `true` | Uploader names/status and the saved-notification upload destination label |
| `url` | `true` | Uploaded URLs in the body; URL-valued QR payloads when text is enabled |
| `text` | `false` | Include recognized QR payload/OCR text in the body, limited to 2048 characters |
| `preview` | `true` | Saved screenshot preview/icon loaded from its file |
| `errorDetails` | `true` | Detailed error messages and unexpected-recording-stop reasons |

With `path: false` and `filename: true`, saved notifications show only the
basename. With `path: true` and `filename: false`, they show only the directory.
With both disabled they use a generic file reference.

These are **notification content controls**, not clipboard or logging controls.
Hiding a URL does not remove the Open button; hide that separately with
`buttons: []`. Hiding paths does not disable the preview: previews pass a file
URI to the notification server, so disable `preview` too if that matters.
Opaque error/recognized text can itself contain paths, URLs or sensitive data;
disable `errorDetails` and leave `text` off when minimizing disclosure.

## Desktop limitations

Opening a selector (including a minimal picker) or reopening recording controls
dismisses existing Snipline desktop notifications and invalidates their buttons.
Queued notifications from before the opening are discarded; late replies are
closed rather than replayed on a later opening. Old upload-error toasts are also
cleared. This dismisses notifications only—it does not cancel an upload or delete
saved files. New operation results can still notify normally.

Hidden UI warmup and fully specified `--no-ui` actions do not dismiss notifications.

The desktop notification server ultimately controls presentation. Some servers
ignore urgency, requested timeouts, replacement IDs or buttons. Replacement
tracking and action permissions are cleared when the session locks or the
notification service restarts. Upload progress is closed when the transfer
finishes/cancels even when its requested timeout is persistent. Hiding Cancel
does not prevent `snipline cancel` from cancelling the transfer.
