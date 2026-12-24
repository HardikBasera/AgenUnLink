# Installs AgenUnLink into the project that is open in Unreal. No restart. It runs in two ways:
#   the line from the README, pasted into the command box at the bottom of Unreal
#   Tools > Execute Python Script..., with this file from the unpacked ZIP
import ctypes
import hashlib
import json
import os
import re
import shutil
import ssl
import subprocess
import urllib.request
import uuid
import zipfile

import unreal


def _agenunlink_install(release, here):
    paths = unreal.Paths
    project = os.path.abspath(paths.convert_relative_path_to_full(paths.get_project_file_path()))
    folder = os.path.dirname(project)
    target = os.path.join(folder, 'Plugins', 'AgenUnLink')
    core = 'UnrealEditor-AgenUnLinkCore.dll'
    engine = '.'.join(unreal.SystemLibrary.get_engine_version().split('.')[:2])

    def ask(text, kind=unreal.AppMsgType.OK):
        if not hasattr(unreal, 'EditorDialog'):   # its plugin is off in this project
            unreal.log_warning(text)
            return unreal.AppReturnType.NO
        return unreal.EditorDialog.show_message('AgenUnLink', text, kind, unreal.AppReturnType.NO)

    def open_tab():
        unreal.SystemLibrary.execute_console_command(None, 'AgenUnLink.Open')

    def get(url):
        # Unreal's own list of certificates: Python can't see the ones that Windows fetches only when it needs them.
        trusted = ssl.create_default_context()
        trusted.load_verify_locations(os.path.join(paths.convert_relative_path_to_full(paths.engine_content_dir()), 'Certificates', 'ThirdParty', 'cacert.pem'))
        return urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'AgenUnLink'}), timeout=60, context=trusted).read()

    def fetch(into):
        about = json.loads(get(release))
        asset = next((a for a in about['assets'] if a['name'].startswith('AgenUnLink-') and a['name'].endswith('-UE' + engine + '.zip')), None)
        if not asset:
            raise RuntimeError('The newest release has no file for Unreal Engine ' + engine + ' yet.')
        data = get(asset['browser_download_url'])
        if asset['digest'] != 'sha256:' + hashlib.sha256(data).hexdigest():
            raise RuntimeError('The download is damaged: its checksum is not the one GitHub gives. Please try again.')
        os.makedirs(into)
        packed = os.path.join(into, 'download.zip')
        with open(packed, 'wb') as file:
            file.write(data)
        with zipfile.ZipFile(packed) as file:
            file.extractall(into)

    def made_for(plugin):
        # The Unreal version that a copy of the plugin was built for, such as 5.8.
        try:
            with open(os.path.join(plugin, 'AgenUnLink.uplugin'), encoding='utf-8-sig') as file:
                found = re.search(r'"EngineVersion"\s*:\s*"(\d+\.\d+)', file.read())
            return found.group(1) if found else ''
        except OSError:
            return ''

    if not project.lower().endswith('.uproject'):
        ask('Open your project first, then run this again.')
        return
    if ctypes.windll.kernel32.GetModuleHandleW(core):
        open_tab()
        return
    # A project that came from another Unreal version brings along the plugin of that version, which can't run here. A clone is its owner's.
    outdated = made_for(target) not in ('', engine) and not any(os.path.exists(os.path.join(target, name)) for name in ('Node', '.git'))
    if os.path.exists(target) and not outdated:
        ask('This project already has the folder Plugins\\AgenUnLink. Switch AgenUnLink on in Edit > Plugins, or delete the folder and run this again.')
        return

    work = os.path.join(folder, 'Saved', 'AgenUnLink-new-' + uuid.uuid4().hex)
    try:
        with unreal.ScopedSlowTask(3, 'Installing AgenUnLink') as task:
            task.make_dialog(False)
            task.enter_progress_frame(1, 'Downloading AgenUnLink from GitHub...')
            source = os.path.join(here, 'AgenUnLink') if here else ''
            if source and made_for(source) == engine:
                shutil.copytree(source, os.path.join(work, 'AgenUnLink'))
            else:
                fetch(work)
            task.enter_progress_frame(1, 'Copying it into your project...')
            os.makedirs(os.path.dirname(target), exist_ok=True)
            # In one step, so that a plugin is never there in part.
            old = os.path.join(work, 'old')
            if outdated:
                os.rename(target, old)
            try:
                os.rename(os.path.join(work, 'AgenUnLink'), target)
            except OSError:
                if outdated:
                    os.rename(old, target)
                raise
            task.enter_progress_frame(1, 'Starting it...')
            try:
                load = ctypes.CDLL(os.path.join(target, 'Binaries', 'Win64', core)).AgenUnLinkLoadIntoEditor
                load.argtypes, load.restype = [ctypes.c_wchar_p], ctypes.c_bool
                running = load(os.path.join(target, 'AgenUnLink.uplugin').replace('\\', '/'))
            except (OSError, AttributeError) as problem:
                unreal.log_warning('AgenUnLink could not be started in the open editor: ' + str(problem))
                running = False
    except Exception as problem:
        unreal.log_warning('AgenUnLink was not installed: ' + str(problem))
        ask('AgenUnLink was not installed.\n\n' + str(problem))
        return
    finally:
        shutil.rmtree(work, ignore_errors=True)

    if running:
        unreal.log('AgenUnLink is installed: ' + target)
        open_tab()
    elif ask('AgenUnLink is installed. It starts with the next start of Unreal.\n\nRestart Unreal now?', unreal.AppMsgType.YES_NO) == unreal.AppReturnType.YES:
        if unreal.EditorLoadingAndSavingUtils.save_dirty_packages_with_dialog(True, True):
            editor = ctypes.create_unicode_buffer(1024)
            ctypes.windll.kernel32.GetModuleFileNameW(None, editor, 1024)
            # The paths go beside the command, not into it: PowerShell would take a quote in a folder's name for the end of the text.
            wait = 'Wait-Process -Id $env:AGENUNLINK_PID -ErrorAction SilentlyContinue; Start-Process -FilePath $env:AGENUNLINK_EDITOR -ArgumentList (\'"\' + $env:AGENUNLINK_PROJECT + \'"\')'
            values = dict(os.environ, AGENUNLINK_PID=str(os.getpid()), AGENUNLINK_EDITOR=editor.value, AGENUNLINK_PROJECT=project)
            subprocess.Popen(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', wait], env=values, creationflags=subprocess.CREATE_NO_WINDOW)
            unreal.SystemLibrary.quit_editor()


_agenunlink_install(globals().get('AGENUNLINK_RELEASE', 'https://api.github.com/repos/HardikBasera/AgenUnLink/releases/latest'),
                    os.path.dirname(os.path.abspath(__file__)) if '__file__' in globals() else '')
