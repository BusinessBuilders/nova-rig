#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
VENV_DIR="$SCRIPT_DIR/.venv"
SERVICE_NAME="gpu-monitor"

echo "=== GPU Monitor Server Setup ==="

# Create venv
if [ ! -d "$VENV_DIR" ]; then
  echo "Creating virtual environment..."
  python3 -m venv "$VENV_DIR"
fi

echo "Installing dependencies..."
"$VENV_DIR/bin/pip" install --upgrade pip -q
"$VENV_DIR/bin/pip" install -r "$SCRIPT_DIR/requirements.txt" -q

echo "Dependencies installed."

# Optional systemd install
if [ "${1:-}" = "--systemd" ]; then
  SERVICE_FILE="$SCRIPT_DIR/$SERVICE_NAME.service"

  if [ ! -f "$SERVICE_FILE" ]; then
    echo "ERROR: $SERVICE_FILE not found"
    exit 1
  fi

  # Template paths into service file before installing
  TEMP_SERVICE="/tmp/$SERVICE_NAME.service"
  sed -e "s|User=.*|User=$(whoami)|" \
      -e "s|WorkingDirectory=.*|WorkingDirectory=$SCRIPT_DIR|" \
      -e "s|ExecStart=.*|ExecStart=$VENV_DIR/bin/python $SCRIPT_DIR/server.py|" \
      "$SERVICE_FILE" > "$TEMP_SERVICE"

  echo "Installing systemd service..."
  sudo cp "$TEMP_SERVICE" /etc/systemd/system/
  rm "$TEMP_SERVICE"
  sudo systemctl daemon-reload
  sudo systemctl enable "$SERVICE_NAME"
  echo "Service installed. Start with: sudo systemctl start $SERVICE_NAME"
else
  echo ""
  echo "To run manually:"
  echo "  $VENV_DIR/bin/python $SCRIPT_DIR/server.py"
  echo ""
  echo "To install as systemd service:"
  echo "  $0 --systemd"
fi
