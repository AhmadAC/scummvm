/* ScummVM - Graphic Adventure Engine
 *
 * ScummVM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "common/memstream.h"
#include "common/savefile.h"
#include "common/system.h"
#include "common/translation.h"

#include "gui/message.h"
#include "gui/saveload.h"

#include "mtropolis/mtropolis.h"
#include "mtropolis/render.h"
#include "mtropolis/runtime.h"

namespace MTropolis {


CompoundVarSaver::CompoundVarSaver(Runtime *runtime, RuntimeObject *object) : _runtime(runtime), _object(object) {
}

bool CompoundVarSaver::writeSave(Common::WriteStream *stream) {
	if (_object == nullptr || !_object->isModifier())
		return false;

	Modifier *modifier = static_cast<Modifier *>(_object);
	Common::SharedPtr<ModifierSaveLoad> saveLoad = modifier->getSaveLoad(_runtime);
	if (!saveLoad)
		return false;

	saveLoad->save(modifier, stream);
	return !stream->err();
}

SaveLoadHooks::~SaveLoadHooks() {
}

void SaveLoadHooks::onLoad(Runtime *runtime, Modifier *saveLoadModifier, Modifier *varModifier) {
}

void SaveLoadHooks::onSave(Runtime *runtime, Modifier *saveLoadModifier, Modifier *varModifier) {
}

SaveLoadMechanismHooks::~SaveLoadMechanismHooks() {
}

bool SaveLoadMechanismHooks::canSaveNow(Runtime *runtime) {
	return false;
}

Common::SharedPtr<ISaveWriter> SaveLoadMechanismHooks::createSaveWriter(Runtime *runtime) {
	return nullptr;
}

bool MTropolisEngine::promptSave(ISaveWriter *writer, const Graphics::Surface *screenshotOverride) {
	Common::String desc;
	int slot;

	Common::SharedPtr<GUI::SaveLoadChooser> dialog(new GUI::SaveLoadChooser(true));

	slot = dialog->runModalWithCurrentTarget();
	desc = dialog->getResultString();

	if (desc.empty()) {
		// create our own description for the saved game, the user didn't enter it
		desc = dialog->createDefaultSaveDescription(slot);
	}

	if (slot < 0)
		return true;

	Common::String saveFileName = getSaveStateName(slot);

	return save(writer, screenshotOverride, saveFileName, desc);
}

bool MTropolisEngine::save(ISaveWriter *writer, const Graphics::Surface *screenshotOverride, const Common::String &saveFileName, const Common::String &desc) {
	ISaveWriter *oldWriter = _saveWriter;

	_saveWriter = writer;

	Common::Error result = writeSaveFile(saveFileName, desc, false, false);

	_saveWriter = oldWriter;

	return result.getCode() == Common::kNoError;
}

Common::Error MTropolisEngine::saveGameState(int slot, const Common::String &desc, bool isAutosave) {
	return writeSaveFile(getSaveStateName(slot), desc, true, isAutosave);
}

Common::Error MTropolisEngine::writeSaveFile(const Common::String &fileName, const Common::String &desc, bool compress, bool isAutosave) {
	// Serialize to memory first, so a failed save doesn't truncate an existing file
	Common::MemoryWriteStreamDynamic buffer(DisposeAfterUse::YES);

	Common::Error result = saveGameStream(&buffer, isAutosave);
	if (result.getCode() != Common::kNoError) {
		warning("Failed to save '%s': %s", fileName.c_str(), result.getDesc().c_str());
		return result;
	}

	Common::ScopedPtr<Common::OutSaveFile> out(_saveFileMan->openForSaving(fileName, compress));
	if (!out)
		return Common::kWritingFailed;

	out->write(buffer.getData(), buffer.size());
	getMetaEngine()->appendExtendedSave(out.get(), getTotalPlayTime(), desc, isAutosave);
	out->finalize();

	return out->err() ? Common::kWritingFailed : Common::kNoError;
}

bool MTropolisEngine::namedSave(ISaveWriter *writer, const Graphics::Surface *screenshotOverride, const Common::String &fileName) {
	return save(writer, screenshotOverride, getUnpromptedSaveFileName(fileName), fileName);
}

bool MTropolisEngine::promptLoad(ISaveReader *reader) {
	Common::String desc;
	int slot;

	{
		Common::SharedPtr<GUI::SaveLoadChooser> dialog(new GUI::SaveLoadChooser(false));
		slot = dialog->runModalWithCurrentTarget();
	}

	if (slot < 0)
		return true;

	Common::String saveFileName = getSaveStateName(slot);

	return load(reader, saveFileName);
}

bool MTropolisEngine::load(ISaveReader *reader, const Common::String &saveFileName) {
	Common::SharedPtr<Common::InSaveFile> in(_saveFileMan->openForLoading(saveFileName));
	if (!in) {
		warning("An error occurred while attempting to open save file '%s'", saveFileName.c_str());
		return false;
	}

	uint32 signature = in->readUint32BE();
	uint32 saveFileVersion = in->readUint32BE();
	if (in->err()) {
		GUI::MessageDialog dialog(_("Failed to read version information from save file"));
		dialog.runModal();

		warning("An error occurred while reading the save file version from '%s'", saveFileName.c_str());
		return false;
	}

	if (signature != kSavegameSignature) {
		GUI::MessageDialog dialog(_("Failed to load save, the save file doesn't contain valid version information."));
		dialog.runModal();

		warning("Save file '%s' version is above the current save file version", saveFileName.c_str());
		return false;
	}

	if (saveFileVersion > kCurrentSaveFileVersion) {
		GUI::MessageDialog dialog(_("Saved game was created with a newer version of ScummVM. Unable to load."));
		dialog.runModal();

		warning("Save file '%s' version is above the current save file version", saveFileName.c_str());
		return false;
	}

	if (saveFileVersion < kEarliestSupportedSaveFileVersion) {
		GUI::MessageDialog dialog(_("Saved game was created with an earlier, incompatible version of ScummVM. Unable to load."));
		dialog.runModal();

		warning("An error occurred while reading file '%s'", saveFileName.c_str());
		return false;
	}

	// The game's own load screen can also open saves made from the ScummVM menu
	if (isMTI()) {
		const int64 start = in->pos();
		if (in->readUint32BE() == kMTIStateSignature)
			return loadMTIState(in.get(), saveFileVersion).getCode() == Common::kNoError;
		in->seek(start);
	}

	if (!reader->readSave(in.get(), saveFileVersion)) {
		GUI::MessageDialog dialog(_("Failed to load save, an error occurred when reading the save game data."));
		dialog.runModal();

		warning("An error occurred while reading file '%s'", saveFileName.c_str());
		return false;
	}

	return true;
}

void MTropolisEngine::removeBrokenSaves() {
	const Common::StringArray fileNames = _saveFileMan->listSavefiles(_targetName + ".*");

	for (const Common::String &fileName : fileNames) {
		Common::ScopedPtr<Common::InSaveFile> in(_saveFileMan->openForLoading(fileName));

		// Leave files that can't be opened alone, they may only be temporarily unavailable
		if (!in)
			continue;

		const uint32 signature = in->readUint32BE();
		in->readUint32BE();	// Version, so that headerless stubs count as broken
		const bool broken = in->eos() || in->err() || signature != kSavegameSignature;
		in.reset();

		if (broken) {
			warning("Removing broken save file '%s'", fileName.c_str());
			_saveFileMan->removeSavefile(fileName);
		}
	}
}

Common::String MTropolisEngine::getUnpromptedSaveFileName(const Common::String &fileName) {
	return _targetName + "." + toCaseInsensitive(fileName);
}

bool MTropolisEngine::namedLoad(ISaveReader *reader, const Common::String &fileName) {
	return load(reader, getUnpromptedSaveFileName(fileName));
}

bool MTropolisEngine::autoSave(ISaveWriter *writer) {
	ISaveWriter *oldWriter = _saveWriter;
	bool oldIsTriggeredAutosave = _isTriggeredAutosave;

	_saveWriter = writer;
	_isTriggeredAutosave = true;

	saveAutosaveIfEnabled();

	_saveWriter = oldWriter;
	_isTriggeredAutosave = oldIsTriggeredAutosave;

	return true;
}

const Graphics::Surface *MTropolisEngine::getSavegameScreenshot() const {
	const Graphics::ManagedSurface *screenshotOverride = _runtime->getSaveScreenshotOverride().get();
	if (screenshotOverride)
		return &screenshotOverride->rawSurface();
	else {
		Window *mainWindow = _runtime->getMainWindow().lock().get();
		if (!mainWindow)
			return nullptr;
		return mainWindow->getSurface().get()->surfacePtr();
	}
}

Common::Error MTropolisEngine::saveGameStream(Common::WriteStream *stream, bool isAutosave) {
	ISaveWriter *saveWriter = _saveWriter;

	Common::SharedPtr<ISaveWriter> mechanismHookWriter;
	if (!saveWriter && isMTI())
		return saveMTIState(stream);

	if (!saveWriter) {
		for (Common::SharedPtr<SaveLoadMechanismHooks> &hooks : _runtime->getHacks().saveLoadMechanismHooks) {
			if (hooks->canSaveNow(_runtime.get())) {
				mechanismHookWriter = hooks->createSaveWriter(_runtime.get());
				saveWriter = mechanismHookWriter.get();
				break;
			}
		}
	}

	if (!saveWriter)
		return Common::Error(Common::kWritingFailed, Common::convertFromU32String(_("An internal error occurred while attempting to write save game data")));

	assert(saveWriter);

	stream->writeUint32BE(kSavegameSignature);
	stream->writeUint32BE(kCurrentSaveFileVersion);

	if (!saveWriter->writeSave(stream) || stream->err())
		return Common::Error(Common::kWritingFailed, Common::convertFromU32String(_("An error occurred while writing the save game")));

	return Common::kNoError;
}

bool MTropolisEngine::canSaveAutosaveCurrently() {
	// Triggered autosaves are always safe
	if (_isTriggeredAutosave)
		return true;

	return canSaveGameStateCurrently();
}

bool MTropolisEngine::canSaveGameStateCurrently(Common::U32String *msg) {
	// MTI can be saved whenever a screen is active, including during cutscenes.
	// Loading restarts that screen.
	if (isMTI())
		return _runtime && _runtime->getProject() && _runtime->getActiveMainScene();

	// Modified: always allow saving, including during battles, cutscenes, and animations.
	return true;
}

bool MTropolisEngine::canLoadGameStateCurrently(Common::U32String *msg) {
	return isMTI() && _runtime && _runtime->getProject() && _runtime->getActiveMainScene();
}

bool MTropolisEngine::isMTI() const {
	return _gameDescription->gameID == GID_MTI;
}

bool MTropolisEngine::getMTIStateVars(Common::Array<Modifier *> &vars) const {
	// The same groups that the game's own Load/Save screen stores
	static const char *const names[] = {"a", "b", "c", "d", "g"};

	const Project *project = _runtime->getProject();

	// Look in the project's own modifiers first, then in the global object list
	const Common::Array<Common::SharedPtr<Modifier> > *lists[] = {&project->getModifiers(), &project->getGlobalModifiers()};

	for (const char *name : names) {
		Modifier *found = nullptr;
		for (const Common::Array<Common::SharedPtr<Modifier> > *list : lists) {
			for (const Common::SharedPtr<Modifier> &modifier : *list) {
				if (!found && modifier && modifier->isCompoundVariable() && caseInsensitiveEqual(modifier->getName(), name))
					found = modifier.get();
			}
		}

		if (!found) {
			warning("Couldn't find MTI global variable group '%s'", name);
			return false;
		}
		vars.push_back(found);
	}

	return true;
}

Common::Error MTropolisEngine::saveMTIState(Common::WriteStream *stream) {
	Common::Array<Modifier *> vars;
	if (!canSaveGameStateCurrently() || !getMTIStateVars(vars))
		return Common::kWritingFailed;

	stream->writeUint32BE(kSavegameSignature);
	stream->writeUint32BE(kCurrentSaveFileVersion);
	stream->writeUint32BE(kMTIStateSignature);
	stream->writeUint32BE(_runtime->getActiveMainScene()->getStaticGUID());

	for (Modifier *var : vars) {
		CompoundVarSaver saver(_runtime.get(), var);
		if (!saver.writeSave(stream))
			return Common::kWritingFailed;
	}

	return stream->err() ? Common::kWritingFailed : Common::kNoError;
}

Common::Error MTropolisEngine::loadGameStream(Common::SeekableReadStream *stream) {
	if (!canLoadGameStateCurrently())
		return Common::kReadingFailed;

	const uint32 signature = stream->readUint32BE();
	const uint32 version = stream->readUint32BE();
	const uint32 stateSignature = stream->readUint32BE();

	if (stream->err() || signature != kSavegameSignature || version != kCurrentSaveFileVersion)
		return Common::kReadingFailed;

	if (stateSignature != kMTIStateSignature)
		return Common::Error(Common::kReadingFailed, "This save was made on the game's own save screen. Load it from there.");

	return loadMTIState(stream, version);
}

Common::Error MTropolisEngine::loadMTIState(Common::ReadStream *stream, uint32 saveFileVersion) {
	const uint32 sceneGUID = stream->readUint32BE();

	// Scenes are the children of subsections, which are the children of sections
	Common::SharedPtr<Structural> scene;
	for (const Common::SharedPtr<Structural> &section : _runtime->getProject()->getChildren())
		for (const Common::SharedPtr<Structural> &subsection : section->getChildren())
			for (const Common::SharedPtr<Structural> &candidate : subsection->getChildren())
				if (candidate->getStaticGUID() == sceneGUID)
					scene = candidate;

	Common::Array<Modifier *> vars;
	if (stream->err() || !scene || !getMTIStateVars(vars))
		return Common::kReadingFailed;

	// Read everything before changing anything, so a bad file leaves the game as it was
	Common::Array<Common::SharedPtr<ModifierSaveLoad> > loaders;
	for (Modifier *var : vars) {
		Common::SharedPtr<ModifierSaveLoad> saveLoad = var->getSaveLoad(_runtime.get());
		if (!saveLoad || !saveLoad->load(var, stream, saveFileVersion))
			return Common::kReadingFailed;
		loaders.push_back(saveLoad);
	}

	for (const Common::SharedPtr<ModifierSaveLoad> &loader : loaders)
		loader->commitLoad();

	// Reloads the screen even if it is the current one
	_runtime->addSceneStateTransition(HighLevelSceneTransition(scene, HighLevelSceneTransition::kTypeChangeToScene, false, false));

	return Common::kNoError;
}

} // End of namespace MTropolis
