# Approved Macs

A Receiver accepts only Macs you have approved. Any other device on the
network gets neither a picture on the iMac nor information about it.

## Approve a Mac

1. Connect from the Mac as usual.
2. The iMac shows a six-digit code in a small window. Enter it in the window
   that opens in TargetBridge on the Mac.
3. The Mac connects, and from then on without a code.

- The code is valid for 2 minutes. After three wrong codes, or **Cancel** on
  the iMac, the Receiver pairs no new Mac for a minute; each further time the
  pause doubles, up to an hour. Approved Macs still connect during a pause.
- One Mac is paired at a time, and up to 32 can be approved.
- **Cancel** on the Mac also stops its automatic reconnecting, like Stop.

## Manage the list

In the Receiver's menu bar icon, **Approved Macs** lists them. Choose one to
remove it; if it is connected, its session ends. **Accept only approved Macs**
turns the check off, so every device that reaches the iMac can connect, as
before 4.0.

## With older versions

| Sender | Receiver | Result |
|---|---|---|
| with pairing | with pairing | code once, then automatic |
| with pairing | older | connects without a code, unprotected |
| older | with pairing | refused; the Receiver says to update that Mac |
| older | with pairing, check turned off | connects as before |

## Sign-in screen mode

Nobody is logged in at the sign-in window who could approve a Mac, so only
Macs approved beforehand can connect there, and no code is shown. The sign-in
screen uses its own copy of the list, which only administrators can change.

- **Install…** copies the current list.
- After approving another Mac, choose **Sign-in screen mode (experimental) →
  Update approved Macs…** once. The menu says when the copy is out of date.
- Removing a Mac asks for the administrator password too, to take it off the
  copy.
- An installation from before this version has no list yet and accepts nobody:
  choose **Update approved Macs…** once.

The check can't be turned off for the sign-in screen.

## What it protects, and what not

- It proves which Mac connects. Each Mac has its own key (P-256) and signs a
  random number from the Receiver for every connection, so recording a
  connection doesn't help to imitate the Mac. The Receiver stores only public
  keys.
- The extra connections for uncompressed video need a random token that only
  the approved Mac receives.
- **It does not encrypt.** Someone who can read the network traffic between
  the two Macs can see the picture, and someone who can change it can take
  over a running connection. Use a direct cable or a network you trust.
- **The Mac does not check the iMac.** It can't tell whether the device that
  answers is really your iMac.
- An unknown device can still connect, be refused, and so make others wait for
  up to 5 seconds each time.

## Files

| File | Content |
|---|---|
| Sender: `~/Library/Application Support/TargetBridge/pairing-key` | this Mac's private key; only your user can read it |
| Receiver: `~/Library/Application Support/TargetBridge Receiver/approved-macs` | public keys and names |
| Receiver: `/Library/Application Support/TargetBridge Receiver/approved-macs` | the sign-in screen's copy |

Deleting `pairing-key` gives the Mac a new identity; it then needs a new code.
Copying it to another Mac lets that Mac in as well. The key is in a file and
not in the keychain, because without a fixed signature macOS would ask for
permission after every update.

For tests, `-requireApprovedMacs NO` as a launch argument turns the check off
for that launch only.
