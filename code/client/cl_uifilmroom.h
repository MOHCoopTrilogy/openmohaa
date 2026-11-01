/*
===========================================================================
HZM coop - the Film Room's demo list (ui/filmroom.urc: `resource HZMDemoList`).
===========================================================================
*/

#pragma once

class UIHZMDemoList : public UIListCtrl
{
    bool m_bRemovePending;

public:
    CLASS_PROTOTYPE(UIHZMDemoList);

protected:
    void     SelectDemo(Event *ev);
    void     PlayDemo(Event *ev);
    void     RenderDemo(Event *ev);
    void     RemoveDemo(Event *ev);
    void     DeleteDemo(Event *ev);
    void     NoDeleteDemo(Event *ev);
    void     RenameDemo(Event *ev);
    void     Refresh(Event *ev);
    void     Filter(Event *ev);
    void     ReplayLength(Event *ev);
    qboolean KeyEvent(int key, unsigned int time) override;
    void     UpdateUIElement(void) override;
    void     Draw(void) override;

public:
    UIHZMDemoList();
    ~UIHZMDemoList();
    void SetupFiles(void);

private:
    str  SelectedFile(void);
    void ShowNothing(void);
};
