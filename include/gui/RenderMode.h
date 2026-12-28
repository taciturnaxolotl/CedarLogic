/*****************************************************************************
   Project: CEDAR Logic Simulator

   RenderMode: global rendering-mode flags. Extracted from the MainApp
   God-singleton (Workstream C). Reach it via renderMode().
     headlessRender - --render mode: load, dump a PNG, exit; suppress modals.
*****************************************************************************/

#pragma once

class RenderMode {
public:
	bool headlessRender = false;
};

RenderMode& renderMode();
