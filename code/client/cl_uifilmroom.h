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
    void     GridToggle(Event *ev);   // [v1.10.62] the visual browser
    void     GridPressed(Event *ev);
    void     DrawGrid(void);
    void     DrawList(void);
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
    void FillList(void);   // [bug-14585]
    void UpdateShot(void);
};
